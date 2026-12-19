# SPDX-License-Identifier: GPL-3.0-only
import json
import os
import socket
import subprocess
import sys
import time

from gi.repository import Gio, GLib

if __name__ != "__main__" or sys.argv[1:] not in (["test-voice"], ["typeless-voice"]):
    raise SystemExit("Use ctest to run in a private session.")

bus = Gio.bus_get_sync(Gio.BusType.SESSION)


def call(path, iface, name, signature=None, args=()):
    return bus.call_sync(
        "org.fcitx.Fcitx5",
        path,
        "org.fcitx.Fcitx." + iface,
        name,
        GLib.Variant(signature, args) if signature else None,
        None,
        0,
        2000,
        None,
    ).unpack()


path, _ = call(
    "/org/freedesktop/portal/inputmethod",
    "InputMethod1",
    "CreateInputContext",
    "(a(ss))",
    ([("program", "voice-check")],),
)


def ic(*args):
    return call(path, "InputContext1", *args)


ic("FocusIn")


def switch(im):
    subprocess.run(["fcitx5-remote", "-s", im], check=True)
    assert subprocess.check_output(["fcitx5-remote", "-n"], text=True).strip() == im


def current():
    return call("/controller", "Controller1", "CurrentInputMethod")[0]


def default_im():
    return call(
        "/controller", "Controller1", "FullInputMethodGroupInfo", "(s)", ("Test",)
    )[1]


switch("keyboard-us")
assert default_im() == "keyboard-de"
switch("typeless-voice")
sock = os.environ["XDG_RUNTIME_DIR"] + "/typeless-voice-ime/inject.sock"


def rpc(msg, split=False):
    with socket.socket(socket.AF_UNIX) as s:
        s.settimeout(1)
        s.connect(sock)
        raw = msg if isinstance(msg, bytes) else json.dumps(msg).encode()
        if split:
            s.sendall(raw[:5])
            time.sleep(0.015)
            raw = raw[5:]
        s.sendall(raw)
        s.shutdown(socket.SHUT_WR)
        return s.recv(128).decode()


commits = []
bus.signal_subscribe(
    None,
    "org.fcitx.Fcitx.InputContext1",
    "CommitString",
    path,
    None,
    0,
    lambda *args: commits.append(args[5].unpack()[0]),
)


def flush():
    for _ in range(20):
        GLib.MainContext.default().iteration(False)
        time.sleep(0.002)


if sys.argv[1] == "typeless-voice":
    with socket.socket(socket.AF_UNIX) as s:
        s.settimeout(1)
        s.connect(sock)
        assert s.recv(128) == b"UNAUTHORIZED"
    print("Non-Typeless client rejected")
    sys.exit(0)
# Empty/cancelled dictation has no commit RPC. Typeless restores the
# primary keyboard, which normally leaves the voice IM as the next toggle.
for end in ("Deactivate", "switch"):
    assert rpc({"op": "ping"}) == "FOCUSED"
    if end == "Deactivate":
        call("/controller", "Controller1", "Deactivate")
    else:
        switch("keyboard-us")
    assert current() == "keyboard-us"
    assert default_im() == "keyboard-de", default_im()
    call("/controller", "Controller1", "Activate")
    assert current() == "keyboard-de"
    switch("keyboard-us")
    switch("typeless-voice")

# A client restoring the secondary IM directly should keep that selection.
switch("keyboard-de")
assert default_im() == "keyboard-de"
switch("keyboard-us")
switch("typeless-voice")
assert rpc({"op": "ping"}) == "FOCUSED"
assert rpc({"op": "surrounding"}) == "ERROR"
assert rpc(b"{broken") == "ERROR"
assert rpc({"op": "commit", "text": ""}) == "ERROR"
commit = {"op": "commit", "text": "语音 Test 🎵"}
assert current() == "typeless-voice"
assert rpc(commit, True) == "OK"
assert current() == "keyboard-us", current()
assert default_im() == "keyboard-de", default_im()
call("/controller", "Controller1", "Activate")
assert current() == "keyboard-de"
switch("typeless-voice")
assert rpc(commit) == "OK"
assert current() == "keyboard-de", current()
assert default_im() == "keyboard-de"
flush()
print("commits", len(commits))
assert commits == [commit["text"]] * 2
switch("typeless-voice")
ic("SetCapability", "(t)", (8,))
assert rpc(commit) == "PASSWORD_FOCUSED"
ic("SetCapability", "(t)", (1 << 36,))
assert rpc(commit) == "PASSWORD_FOCUSED"
assert current() == "typeless-voice"
ic("SetCapability", "(t)", (0,))
switch("keyboard-us")
assert rpc(commit) == "NO_ENGINE"
assert current() == "keyboard-us"
ic("FocusOut")
assert rpc(commit) == "NO_FOCUS"
ic("FocusIn")
switch("typeless-voice")
with socket.socket(socket.AF_UNIX) as pending:
    pending.settimeout(1)
    pending.connect(sock)
    pending.sendall(b'{"op":"commit",')
    time.sleep(0.025)
    ic("FocusOut")
    pending.sendall(b'"text":"discard"}')
    pending.shutdown(socket.SHUT_WR)
    assert pending.recv(128) == b"NO_FOCUS"
flush()
assert len(commits) == 2
print(
    "Passed focus, direct Unicode commit, fragmented messages, malformed inputs, password, sensitive field, inactive engine and no focus."
)
