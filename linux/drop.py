"""Drags files onto an X11 window the way a file manager does: python3 linux/drop.py WINDOW_ID FILE..."""
import pathlib, sys, time
from Xlib import X, Xatom, display
from Xlib.protocol import event
d = display.Display(); atom = d.intern_atom; target = d.create_resource_object("window", int(sys.argv[1]))
uris = "".join(pathlib.Path(f).resolve().as_uri() + "\r\n" for f in sys.argv[2:]).encode()
me = d.screen().root.create_window(0, 0, 1, 1, 0, X.CopyFromParent)
sel, kind, copy = atom("XdndSelection"), atom("text/uri-list"), atom("XdndActionCopy")
assert target.get_full_property(atom("XdndAware"), Xatom.ATOM).value[0] == 5
def tell(name, *data):
    target.send_event(event.ClientMessage(window=target, client_type=atom(name), data=(32, [me.id, *data] + [0] * (4 - len(data))))); d.flush()
def wait(name):
    end = time.time() + 10
    while time.time() < end:
        while d.pending_events():
            e = d.next_event()
            if e.type == X.SelectionRequest:
                assert e.target == kind
                e.requestor.change_property(e.property, kind, 8, uris)
                e.requestor.send_event(event.SelectionNotify(time=e.time, requestor=e.requestor, selection=e.selection, target=e.target, property=e.property)); d.flush()
            elif e.type == X.ClientMessage and e.client_type == atom(name): return e.data[1]
        time.sleep(.02)
    sys.exit(f"no {name}")
me.set_selection_owner(sel, X.CurrentTime)
tell("XdndEnter", 5 << 24, atom("text/plain"), kind)
tell("XdndPosition", 0, 300 << 16 | 300, X.CurrentTime, copy)
assert wait("XdndStatus")[1] & 1, "it doesn't want files"
tell("XdndDrop", 0, X.CurrentTime)
assert wait("XdndFinished")[1] & 1, "it didn't take them"
