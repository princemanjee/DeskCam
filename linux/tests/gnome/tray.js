// The user in front of DeskCam's tray icon, for desktop_tests. It asks for the menu and clicks in it by the same calls
// as Ubuntu's tray, which has to know the icon for that.
//   gjs tray.js lines                     the grey lines at the top
//   gjs tray.js items [<item>]            everything in the menu, or below this item, a line each: grey ones in
//                                         brackets, a chosen one with *
//   gjs tray.js menu <item> [<size>]      clicks an item, or one under Resolution
const {Gio, GLib} = imports.gi;
const System = imports.system;

const [what, ...names] = ARGV;
const bus = Gio.bus_get_sync(Gio.BusType.SESSION, null);
const call = (service, path, name, method, values) =>
    bus.call_sync(service, path, name, method, values, null, 0, 3000, null).recursiveUnpack();
const property = (service, path, name, key) =>
    call(service, path, 'org.freedesktop.DBus.Properties', 'Get', new GLib.Variant('(ss)', [name, key]))[0];

function fail(text) {
    printerr(text);
    System.exit(1);
}

const kWatcher = 'org.kde.StatusNotifierWatcher', kItem = 'org.kde.StatusNotifierItem', kMenu = 'com.canonical.dbusmenu';
const kBus = 'org.freedesktop.DBus';
const lives = service => call(kBus, '/org/freedesktop/DBus', kBus, 'NameHasOwner', new GLib.Variant('(s)', [service]))[0];
const processOf = service => call(kBus, '/org/freedesktop/DBus', kBus, 'GetConnectionUnixProcessID', new GLib.Variant('(s)', [service]))[0];
const own = GLib.getenv('DESKCAM_TEST_PROCESS'); // Which one, when two have an icon.
// GNOME writes <name on the bus>@<path>, Xfce <name on the bus><path>.
const parts = icon => /^([^@/]+)@?(.*)$/.exec(icon).slice(1);
// Plasma keeps icons of its own there.
const ours = icon => {
    try {
        return property(...parts(icon), kItem, 'Id').startsWith('DeskCam');
    } catch {
        return false; // It went away while it was looked at.
    }
};
let icons = [];
for (let i = 0; i < 50 && !icons.length; i++) {
    // The tray lists the icon of a program that was killed for a while longer.
    icons = property(kWatcher, '/StatusNotifierWatcher', kWatcher, 'RegisteredStatusNotifierItems').filter(icon => lives(parts(icon)[0])
        && (!own || String(processOf(parts(icon)[0])) === own) && ours(icon));
    if (!icons.length)
        GLib.usleep(100000);
}
if (icons.length !== 1)
    fail(`the tray has ${icons.length} icons`);
const [service, path] = parts(icons[0]);
const menu = property(service, path, kItem, 'Menu');
call(service, menu, kMenu, 'AboutToShow', new GLib.Variant('(i)', [0]));
const [, [, , top]] = call(service, menu, kMenu, 'GetLayout', new GLib.Variant('(iias)', [0, -1, []]));

const shown = items => items.filter(([, about]) => about.visible !== false);
const label = about => (about.label ?? '').replace('_', '');

function find(items, name) {
    const item = shown(items).find(([, about]) => label(about) === name);
    if (!item || item[1].enabled === false)
        fail(`the tray's menu has no ${name} to click`);
    return item;
}

if (what === 'menu') {
    const [first, second] = names;
    let item = find(top, first);
    if (second)
        item = find(item[2], second);
    call(service, menu, kMenu, 'Event', new GLib.Variant('(isvu)', [item[0], 'clicked', new GLib.Variant('s', ''), 0]));
} else {
    const words = shown(names.length ? find(top, names[0])[2] : top).filter(([, about]) => about.type !== 'separator')
        .map(([, about]) => about.enabled === false ? `(${label(about)})` : label(about) + (about['toggle-state'] === 1 ? '*' : ''));
    const end = words.findIndex(text => !text.startsWith('('));
    print((what === 'lines' ? words.slice(0, end).map(text => text.slice(1, -1)) : words).join('\n'));
}
