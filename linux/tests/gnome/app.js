// The user in front of DeskCam's own window, for desktop_tests. A menu opens on Wayland only after a real key or click,
// so this uses the keyboard.
//   gjs app.js lines                      what the window says
//   gjs app.js shown                      whether the window is open
//   gjs app.js menu <item> [<size>]       opens Menu and picks an item, or one under Resolution
//   gjs app.js button <name>              presses a button
//   gjs app.js close    gjs app.js minimise    as the desktop does it, with Alt+F4 and Super+H; fails when that did nothing
//                                         (on Plasma by its window manager, which takes no made-up keys)
//   gjs app.js notification <title>       waits until the desktop shows a notification
imports.searchPath.unshift(imports.gi.GLib.path_get_dirname(imports.system.programInvocationName));
const {User, all, fail, is, key, pause, proveShortcuts, until, ALT, DOWN, F4, RETURN, RIGHT, SHIFT, SPACE, SUPER, TAB} = imports.user;
const {Atspi, Gio, GLib} = imports.gi;

const [what, ...names] = ARGV;
const user = new User('DeskCam');
const kWindow = 'filler'; // What Qt calls a window.
const kPlasma = GLib.getenv('XDG_CURRENT_DESKTOP') === 'KDE';
const active = is(Atspi.StateType.ACTIVE), focused = is(Atspi.StateType.FOCUSED);

function toFront() {
    key(SHIFT); // The first key brings the keyboard, and without one no window is the active one.
    user.wait(kWindow, 'DeskCam');
    for (let i = 0; i < 6; i++) {
        pause(100);
        if (active(user.find(kWindow, 'DeskCam')))
            return;
        key(ALT, TAB);
    }
    fail('DeskCam does not come to the front');
}

// Qt does not tell the names of an open menu, so these are found by their order. Grey ones are passed over. That the
// right one was picked shows in what DeskCam then does.
const kItems = [/^Choose window or monitor/, /^Choose camera$/, /^Show preview$/, /^(Start|Stop) camera$/, /^Resolution$/,
    /^(Send to|Stop sending)$/, /^Receive from my machines$/, /^About DeskCam$/, /^Quit$/];
const kSizes = [/^1280 x 720$/, /^1920 x 1080$/];

function goTo(items, name, downs) {
    const at = items.findIndex(item => item.test(name));
    if (at < 0)
        fail(`no such item: ${name}`);
    for (let i = 0; i < at + downs; i++)
        key(DOWN);
}

// Plasma's panel has so much in it that a look at all of it takes longer than a notification stays. So only a few levels
// into each of its windows.
function waitOnPlasma(title) {
    const desktop = Atspi.get_desktop(0);
    const has = window => {
        try {
            return [...all(window, 37)].some(n => n.get_role_name() === 'notification' && n.get_name() === title);
        } catch {
            return false; // It went away while it was looked at.
        }
    };
    const shown = () => {
        for (let i = 0; i < desktop.get_child_count(); i++) {
            const app = desktop.get_child_at_index(i);
            if (app?.get_name() !== 'plasmashell')
                continue;
            for (let k = app.get_child_count() - 1; k >= 0; k--) {
                if (has(app.get_child_at_index(k)))
                    return true;
            }
        }
        return false;
    };
    if (!until(shown, 100))
        fail(`Plasma shows no notification "${title}"`);
}

// A function, because gjs takes the last value of a script for its exit code.
function byItsManager(does) {
    const script = `${GLib.path_get_dirname(imports.system.programInvocationName)}/../plasma/window.sh`;
    const manager = Gio.Subprocess.new(['sh', script, 'DeskCam', does], Gio.SubprocessFlags.NONE);
    if (!manager.wait(null) || !manager.get_successful())
        fail(`Plasma's window manager could not ${what}`);
}

if (what === 'lines') {
    print([...all(user.wait(kWindow, 'DeskCam'))].find(n => n.get_role_name() === 'label').get_name());
} else if (what === 'shown') {
    const window = user.find(kWindow, 'DeskCam');
    print(window !== null && is(Atspi.StateType.SHOWING)(window) ? 'yes' : 'no');
} else if (what === 'button') {
    user.press('button', names[0]);
} else if (what === 'notification') {
    if (kPlasma)
        waitOnPlasma(names[0]);
    else
        new User('gnome-shell').wait('label', names[0]);
} else if (kPlasma && (what === 'close' || what === 'minimise')) {
    byItsManager(what === 'close' ? 'w.closeWindow()' : 'w.minimized = true');
} else if (what === 'close' || what === 'minimise') {
    proveShortcuts();
    toFront();
    if (what === 'close')
        key(ALT, F4);
    else
        key(SUPER, 0x68);
    // The desktop takes shortcuts and DeskCam was the active window, so it is the one that has to react.
    const left = () => {
        try {
            const window = user.find(kWindow, 'DeskCam');
            return !window || !active(window);
        } catch {
            return true; // It went away while it was looked at.
        }
    };
    if (!until(left))
        fail(`GNOME takes shortcuts, but DeskCam's window did not ${what}`);
} else {
    toFront();
    for (let i = 0; i < 6 && !focused(user.wait('push button menu', 'Menu')); i++)
        key(TAB);
    key(SPACE);
    user.wait('push button menu', 'Menu', is(Atspi.StateType.PRESSED)); // The menu is open.
    pause(150);
    goTo(kItems, names[0], 1);
    if (names.length > 1) {
        key(RIGHT); // Which also goes to the first one there.
        goTo(kSizes, names[1], 0);
    }
    key(RETURN);
}
