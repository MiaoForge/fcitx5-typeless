// SPDX-License-Identifier: GPL-3.0-only
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fcitx-utils/event.h>
#include <fcitx/addonfactory.h>
#include <fcitx/addonmanager.h>
#include <fcitx/event.h>
#include <fcitx/inputcontext.h>
#include <fcitx/inputmethodengine.h>
#include <fcitx/inputmethodmanager.h>
#include <fcitx/instance.h>
#include <fcntl.h>
#include <json-c/json.h>
#include <memory>
#include <string>
#include <string_view>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#include <utility>
using namespace fcitx;
namespace {
#ifndef TEST_PEER
constexpr auto peer = "/opt/Typeless/typeless";
#else
constexpr auto peer = TEST_PEER;
#endif
bool allowed(int fd) {
  ucred cred{};
  socklen_t size = sizeof cred;
  if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cred, &size) ||
      cred.uid != getuid())
    return false;
  struct stat expected{}, actual{};
  auto path = "/proc/" + std::to_string(cred.pid) + "/exe";
  return !stat(peer, &expected) && !stat(path.c_str(), &actual) &&
         expected.st_dev == actual.st_dev && expected.st_ino == actual.st_ino;
}
class Voice final : public InputMethodEngine {
  Instance *instance;
  // Selecting a non-primary IM changes the group's default. Remember it
  // before Typeless switches, including when the primary keyboard is active.
  std::unique_ptr<HandlerTableEntry<EventHandler>> activation, switched;
  std::string savedGroup, savedDefault, previous;
  ICUUID origin{};
  void rememberDefault() {
    const auto &group = instance->inputMethodManager().currentGroup();
    if (group.name() != savedGroup) {
      savedGroup = group.name();
      savedDefault.clear();
      previous.clear();
    }
    if (group.defaultInputMethod() != "typeless-voice")
      savedDefault = group.defaultInputMethod();
  }

  void restore() {
    auto *ic = instance->lastFocusedInputContext();
    if (!ic || ic->uuid() != origin || ic->uuid() != target ||
        !ic->hasFocus() || previous.empty() ||
        instance->inputMethod(ic) != "typeless-voice")
      return;
    const auto &group = instance->inputMethodManager().currentGroup();
    if (group.name() != savedGroup || group.inputMethodList().empty())
      return;
    auto im = std::exchange(previous, {});
    instance->setCurrentInputMethod(ic, im, false);
  }

  // Typeless may return to the primary keyboard without sending a commit
  // (silence, cancellation or fallback). The same switch occurs on success.
  // Repair only the next toggle, never activate an IM in another context.
  void leftVoice(InputContextSwitchInputMethodEvent &event) {
    if (event.oldInputMethod() != "typeless-voice" ||
        event.reason() == InputMethodSwitchedReason::GroupChange)
      return;
    auto *ic = event.inputContext();
    const auto &group = instance->inputMethodManager().currentGroup();
    if (ic->uuid() != origin || !ic->hasFocus() ||
        instance->lastFocusedInputContext() != ic ||
        group.name() != savedGroup || group.inputMethodList().empty() ||
        group.defaultInputMethod() != "typeless-voice" ||
        savedDefault.empty() ||
        instance->inputMethod(ic) != group.inputMethodList().front().name())
      return;
    previous.clear();
    for (const auto &entry : group.inputMethodList()) {
      if (entry.name() == savedDefault) {
        const auto fallback = savedDefault;
        instance->setCurrentInputMethod(nullptr, fallback, false);
        return;
      }
    }
  }

  int listener = -1, client = -1, lock = -1;
  std::string location, frame;
  bool owns = false;
  ICUUID target{};
  bool focused = false;
  uint64_t deadline = 0;
  std::unique_ptr<EventSourceIO> incoming;
  std::unique_ptr<EventSourceTime> timer;
  void finish(const char *reply) {
    if (client < 0)
      return;
    if (reply)
      send(client, reply, strlen(reply), MSG_NOSIGNAL | MSG_DONTWAIT);
    close(client);
    client = -1;
    frame.clear();
  }
  const char *process() {
    using namespace std;
    unique_ptr<json_tokener, decltype(&json_tokener_free)> tok(
        json_tokener_new_ex(8), json_tokener_free);
    if (!tok)
      return "ERROR";
    json_tokener_set_flags(tok.get(),
                           JSON_TOKENER_STRICT | JSON_TOKENER_VALIDATE_UTF8);
    unique_ptr<json_object, decltype(&json_object_put)> obj(
        json_tokener_parse_ex(tok.get(), frame.data(), frame.size()),
        json_object_put);
    if (!obj || !json_object_is_type(obj.get(), json_type_object) ||
        json_tokener_get_parse_end(tok.get()) != frame.size())
      return "ERROR";
    auto field = [&](const char *name) -> string_view {
      auto v = json_object_object_get(obj.get(), name);
      if (!json_object_is_type(v, json_type_string))
        return {};
      return {json_object_get_string(v), size_t(json_object_get_string_len(v))};
    };
    auto op = field("op");
    bool probe = op == "ping" || op == "status" ||
                 (!json_object_object_get(obj.get(), "op") &&
                  !json_object_object_get(obj.get(), "text"));
    if (!probe && op != "commit")
      return "ERROR";
    auto ic = instance->lastFocusedInputContext();
    if (!ic || !ic->hasFocus() || !focused || ic->uuid() != target)
      return probe ? "UNFOCUSED" : "NO_FOCUS";
    auto flags = ic->capabilityFlags();
    if (flags.testAny(CapabilityFlag::PasswordOrSensitive))
      return "PASSWORD_FOCUSED";
    if (probe)
      return flags.test(CapabilityFlag::SurroundingText) ? "FOCUSED_EDITABLE"
                                                         : "FOCUSED";
    if (instance->inputMethod(ic) != "typeless-voice")
      return "NO_ENGINE";
    auto text = field("text");
    if (text.empty() || text.find('\0') != string_view::npos)
      return "ERROR";
    ic->commitString(string(text));
    // Never signal a failed insertion after the text has already been sent.
    try {
      restore();
    } catch (...) {
    }
    return "OK";
  }
  // Read a bounded frame without blocking the Fcitx event loop. EOF delimits
  // JSON.
  void drain() {
    if (client < 0)
      return;
    if (now(CLOCK_MONOTONIC) > deadline) {
      finish("ERROR");
      return;
    }
    char buf[4096];
    for (;;) {
      auto n = recv(client, buf, sizeof buf, MSG_DONTWAIT);
      if (n == 0) {
        finish(process());
        return;
      }
      if (n < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) {
          timer->setTime(now(CLOCK_MONOTONIC) + 2000);
          timer->setOneShot();
          return;
        }
        finish(nullptr);
        return;
      }
      if (frame.size() + n > 65536) {
        finish("ERROR");
        return;
      }
      frame.append(buf, n);
    }
  }
  void acceptOne() {
    int fd = accept4(listener, nullptr, nullptr, SOCK_CLOEXEC | SOCK_NONBLOCK);
    if (fd < 0)
      return;
    if (client >= 0) {
      close(fd);
      return;
    }
    client = fd;
    if (!allowed(fd)) {
      finish("UNAUTHORIZED");
      return;
    }
    auto ic = instance->lastFocusedInputContext();
    focused = ic && ic->hasFocus();
    if (focused)
      target = ic->uuid();
    deadline = now(CLOCK_MONOTONIC) + 250000;
    drain();
  }

public:
  explicit Voice(Instance *i) : instance(i) {}
  void keyEvent(const InputMethodEntry &, KeyEvent &) override {}
  void activate(const InputMethodEntry &, InputContextEvent &event) override {
    rememberDefault();
    if (event.type() != EventType::InputContextSwitchInputMethod)
      return;
    auto &change = static_cast<InputContextSwitchInputMethodEvent &>(event);
    previous.clear();
    if (change.reason() == InputMethodSwitchedReason::GroupChange ||
        change.oldInputMethod() == "typeless-voice")
      return;
    origin = event.inputContext()->uuid();
    previous = change.oldInputMethod();
  }
  bool init() {
    activation =
        instance->watchEvent<EventType::InputContextInputMethodActivated>(
            EventWatcherPhase::PostInputMethod,
            [this](auto &) { rememberDefault(); });
    switched = instance->watchEvent<EventType::InputContextSwitchInputMethod>(
        EventWatcherPhase::PostInputMethod,
        [this](auto &event) { leftVoice(event); });
    const char *rt = getenv("XDG_RUNTIME_DIR");
    if (!rt || *rt != '/')
      return false;
    std::string dir = std::string(rt) + "/typeless-voice-ime";
    if (mkdir(dir.c_str(), 0700) && errno != EEXIST)
      return false;
    struct stat st{};
    if (lstat(dir.c_str(), &st) || !S_ISDIR(st.st_mode) ||
        st.st_uid != getuid() || (st.st_mode & 077))
      return false;
    lock = open((dir + "/local.lock").c_str(),
                O_CREAT | O_NOFOLLOW | O_RDWR | O_CLOEXEC, 0600);
    if (lock < 0 || flock(lock, LOCK_EX | LOCK_NB))
      return false;
    location = dir + "/inject.sock";
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    if (location.size() >= sizeof addr.sun_path)
      return false;
    strcpy(addr.sun_path, location.c_str());
    listener = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (listener < 0)
      return false;
    if (!lstat(location.c_str(), &st)) {
      if (!S_ISSOCK(st.st_mode) || st.st_uid != getuid())
        return false;
      int check =
          socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
      if (check < 0)
        return false;
      bool stale = connect(check, (sockaddr *)&addr, sizeof addr) < 0 &&
                   errno == ECONNREFUSED;
      close(check);
      if (!stale || unlink(location.c_str()))
        return false;
    }
    if (bind(listener, (sockaddr *)&addr, sizeof addr))
      return false;
    owns = true;
    if (chmod(location.c_str(), 0600) || listen(listener, 8))
      return false;
    auto &loop = instance->eventLoop();
    timer = loop.addTimeEvent(CLOCK_MONOTONIC, 0, 1000, [this](auto *, auto) {
      try {
        drain();
      } catch (...) {
        finish("TIMEOUT");
      }
      return true;
    });
    timer->setEnabled(false);
    incoming =
        loop.addIOEvent(listener, IOEventFlag::In, [this](auto *, int, auto) {
          try {
            acceptOne();
          } catch (...) {
            finish("TIMEOUT");
          }
          return true;
        });
    return true;
  }
  ~Voice() override {
    incoming.reset();
    timer.reset();
    finish(nullptr);
    if (owns)
      unlink(location.c_str());
    if (listener >= 0)
      close(listener);
    if (lock >= 0)
      close(lock);
  }
};
class Factory : public AddonFactory {
  AddonInstance *create(AddonManager *m) override {
    try {
      auto v = std::make_unique<Voice>(m->instance());
      if (v->init())
        return v.release();
    } catch (...) {
    }
    return nullptr;
  }
};
} // namespace
FCITX_ADDON_FACTORY_V2(TypelessVoiceIME, Factory)
