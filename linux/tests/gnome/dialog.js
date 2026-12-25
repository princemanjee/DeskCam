// The user in front of GNOME's own dialog for sharing the screen, for gnome_tests: by its accessible names, and with
// the keyboard where the dialog wants that.
//   gjs dialog.js window <title>    gjs dialog.js monitor    gjs dialog.js cancel
// It says who asks, in the words of the dialog.
imports.gi.versions.Atspi = '2.0';
const {Atspi, Gio, GLib} = imports.gi;
const System = imports.system;

const TAB = 0xff09, SPACE = 0x20, SHIFT = 0xffe1;
const [what, title] = ARGV;
Atspi.init();

function* all(node, depth = 0) {
    if (!node || depth > 40)
        return;
    yield node;
    for (let i = 0; i < node.get_child_count(); i++)
        yield* all(node.get_child_at_index(i), depth + 1);
}

function find(role, name) {
    const desktop = Atspi.get_desktop(0);
    for (let i = 0; i < desktop.get_child_count(); i++) {
        const app = desktop.get_child_at_index(i);
        if (!app?.get_name()?.includes('portal-gnome'))
            continue;
        for (const node of all(app)) {
            if (node.get_role_name() === role && (name === undefined || node.get_name() === name))
                return node;
        }
    }
    return null;
}

// News from the dialog only comes while the loop runs.
function pause(ms) {
    const loop = new GLib.MainLoop(null, false);
    GLib.timeout_add(GLib.PRIORITY_LOW, ms, () => { loop.quit(); return GLib.SOURCE_REMOVE; });
    loop.run();
}

// Things come and go while the dialog is built, so it looks again until it is there.
function wait(role, name, good = () => true) {
    for (let i = 0; i < 100; i++) {
        try {
            const node = find(role, name);
            if (node && good(node))
                return node;
        } catch {
            // It went away while it was looked at.
        }
        pause(50);
    }
    printerr(`the dialog has no ${role} "${name}"`);
    return System.exit(1);
}

const is = state => node => node.get_state_set().contains(state);
const press = (role, name) => wait(role, name, is(Atspi.StateType.SENSITIVE)).get_action_iface().do_action(0);

const bus = Gio.bus_get_sync(Gio.BusType.SESSION, null);
const kRemote = 'org.gnome.Mutter.RemoteDesktop';
const call = (path, name, method, values) => bus.call_sync(kRemote, path, name, method, values, null, 0, -1, null);
const [remote] = call('/org/gnome/Mutter/RemoteDesktop', kRemote, 'CreateSession', null).deepUnpack();
call(remote, `${kRemote}.Session`, 'Start', null);
function key(sign) {
    for (const down of [true, false])
        call(remote, `${kRemote}.Session`, 'NotifyKeyboardKeysym', new GLib.Variant('(ub)', [sign, down]));
    pause(150);
}

wait('frame', 'Share Screen');
key(SHIFT); // The first key brings the keyboard, and without one no window is the active one.
wait('frame', 'Share Screen', is(Atspi.StateType.ACTIVE));
const question = [...all(find('frame', 'Share Screen'))].find(n => n.get_role_name() === 'label' && n.get_name().includes('share'));
print(question?.get_name() ?? '');

if (what === 'cancel') {
    press('button', 'Cancel');
} else {
    if (what === 'window') {
        press('page tab', 'Window');
        wait('list item', title);
        for (let i = 0; i < 12 && !is(Atspi.StateType.FOCUSED)(wait('list item', title)); i++)
            key(TAB);
        key(SPACE);
        wait('list item', title, is(Atspi.StateType.SELECTED));
    } else {
        press('page tab', 'Display');
        if (!is(Atspi.StateType.PRESSED)(wait('toggle button'))) // The only monitor is picked already.
            press('toggle button');
    }
    press('button', 'Share');
}
