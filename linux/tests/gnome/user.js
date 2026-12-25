// What a made-up user can do on the desktop: find things by their accessible names, press them, and use the keyboard.
// For dialog.js and app.js.
imports.gi.versions.Atspi = '2.0';
const {Atspi, Gio, GLib} = imports.gi;
const System = imports.system;

var TAB = 0xff09, SPACE = 0x20, RETURN = 0xff0d, RIGHT = 0xff53, DOWN = 0xff54, SHIFT = 0xffe1, ALT = 0xffe9,
    SUPER = 0xffeb, F4 = 0xffc1;
Atspi.init();

var all = function* (node, depth = 0) {
    if (!node || depth > 40)
        return;
    yield node;
    for (let i = 0; i < node.get_child_count(); i++)
        yield* all(node.get_child_at_index(i), depth + 1);
};

// News from the other program only comes while the loop runs.
var pause = function (ms) {
    const loop = new GLib.MainLoop(null, false);
    GLib.timeout_add(GLib.PRIORITY_LOW, ms, () => { loop.quit(); return GLib.SOURCE_REMOVE; });
    loop.run();
};

var is = state => node => node.get_state_set().contains(state);

var fail = function (text) {
    printerr(text);
    System.exit(1);
};

// The things of the programs with this in their name.
var User = class {
    constructor(program) {
        this.program = program;
    }

    find(role, name) {
        const desktop = Atspi.get_desktop(0);
        for (let i = 0; i < desktop.get_child_count(); i++) {
            const app = desktop.get_child_at_index(i);
            if (!app?.get_name()?.includes(this.program))
                continue;
            for (const node of all(app)) {
                if (node.get_role_name() === role && (name === undefined || node.get_name() === name))
                    return node;
            }
        }
        return null;
    }

    // Things come and go while a window is built, so it looks again until it is there.
    wait(role, name, good = () => true, tries = 100) {
        for (let i = 0; i < tries; i++) {
            try {
                const node = this.find(role, name);
                if (node && good(node))
                    return node;
            } catch {
                // It went away while it was looked at.
            }
            pause(50);
        }
        return fail(`${this.program} has no ${role} "${name}"`);
    }

    press(role, name) {
        this.wait(role, name, is(Atspi.StateType.SENSITIVE)).get_action_iface().do_action(0);
    }
};

const kRemote = 'org.gnome.Mutter.RemoteDesktop';
let session = null;
const send = (service, path, name, method, values) =>
    Gio.bus_get_sync(Gio.BusType.SESSION, null).call_sync(service, path, name, method, values, null, 0, -1, null);
const call = (path, name, method, values) => send(kRemote, path, name, method, values);

// Looks again until it is so.
var until = function (good, tries = 60) {
    for (let i = 0; i < tries; i++) {
        if (good())
            return true;
        pause(50);
    }
    return false;
};

// GNOME can be there, with an active window, and still take no shortcut. So Super has to open the overview first, or
// nobody could say later whether the desktop or the program took no notice of Alt+F4.
var proveShortcuts = function () {
    const overview = (method, ...values) => send('org.gnome.Shell', '/org/gnome/Shell', 'org.freedesktop.DBus.Properties', method,
        new GLib.Variant(method === 'Get' ? '(ss)' : '(ssv)', ['org.gnome.Shell', 'OverviewActive', ...values])).recursiveUnpack()[0];
    key(SUPER);
    if (!until(() => overview('Get')))
        fail('GNOME takes no shortcuts: Super did not open the overview');
    pause(300); // Until it is open.
    overview('Set', new GLib.Variant('b', false));
    if (!until(() => !overview('Get')))
        fail('GNOME does not close the overview');
};

// Presses the keys together, as in Alt+F4.
var key = function (...signs) {
    if (!session) {
        [session] = call('/org/gnome/Mutter/RemoteDesktop', kRemote, 'CreateSession', null).deepUnpack();
        call(session, `${kRemote}.Session`, 'Start', null);
    }
    const press = (sign, down) => call(session, `${kRemote}.Session`, 'NotifyKeyboardKeysym', new GLib.Variant('(ub)', [sign, down]));
    for (const sign of signs)
        press(sign, true);
    for (const sign of signs.reverse())
        press(sign, false);
    pause(150);
};
