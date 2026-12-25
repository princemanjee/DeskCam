// The user on Xfce, with the real mouse of the X server, for xfce_tests and `bun run linux:desktop --measure`.
//   gjs mouse.js click <program> <role> <name>    moves the pointer to the middle of this thing and clicks
//   gjs mouse.js box <program> <role> <name>      where it is on the screen: x y width height
//   gjs mouse.js tray <item> [<item below>]       clicks DeskCam's icon with the right button, then goes to these in its
//                                                 menu with the keyboard, as the menu does not tell where they are
//   gjs mouse.js icon                             clicks the icon with the left button
//   gjs mouse.js shown <program> <text>           waits until the program shows a text that begins like this
const kGnome = `${imports.gi.GLib.path_get_dirname(imports.system.programInvocationName)}/../gnome`;
imports.searchPath.unshift(kGnome);
const {all, fail, is, pause} = imports.user;
const {Atspi, Gio, GLib} = imports.gi;

const kPanel = 'xfce4-panel';
const [what, ...names] = ARGV;

// Qt tells places in its own units, which are larger than a pixel on a display with a scale.
const kScale = Number(GLib.getenv('DESKCAM_SCALE') ?? 1);
const scaled = place => Object.fromEntries(['x', 'y', 'width', 'height'].map(key => [key, Math.round(place[key] * kScale)]));

function mouse(...words) {
    const tool = Gio.Subprocess.new(['xdotool', ...words.map(String)], Gio.SubprocessFlags.NONE);
    tool.wait(null);
    if (!tool.get_successful())
        fail(`xdotool ${words.join(' ')}`);
    pause(60);
}

// Things that are not on the screen have a place far outside of it.
function box(node) {
    const place = node.get_component_iface()?.get_extents(Atspi.CoordType.SCREEN);
    return place && place.x >= 0 && place.y >= 0 && place.width > 1 && place.height > 1 ? place : null;
}

// Its place, once it stays there: menus and windows move while they open.
function settled(find, text) {
    let before = '';
    for (let i = 0; i < 80; i++) {
        let place = null;
        try {
            place = find();
        } catch {
            // It went away while it was looked at.
        }
        const now = place ? [place.x, place.y, place.width, place.height].join(' ') : '';
        if (now && now === before)
            return place;
        before = now;
        pause(60);
    }
    return fail(`there is no ${text} on the screen`);
}

function click(place, button = 1) {
    mouse('mousemove', Math.round(place.x + place.width / 2), Math.round(place.y + place.height / 2));
    mouse('click', button);
}

function find(program, good) {
    const desktop = Atspi.get_desktop(0);
    for (let i = 0; i < desktop.get_child_count(); i++) {
        const app = desktop.get_child_at_index(i);
        if (!app?.get_name()?.includes(program))
            continue;
        for (const node of all(app)) {
            if (good(node))
                return node;
        }
    }
    return null;
}

const visible = is(Atspi.StateType.SHOWING);
const thing = (program, role, name) => scaled(settled(() => {
    let place = null;
    find(program, node => node.get_role_name() === role && node.get_name() === name && visible(node) && (place = box(node)) !== null);
    return place;
}, `${role} "${name}" of ${program}`));

// The tray's buttons have no name. DeskCam's is the only one there.
const icon = () => settled(() => {
    let place = null;
    find(kPanel, node => node.get_role_name() === 'button' && !node.get_name() && (place = box(node)) !== null && place.y < 30);
    return place;
}, 'icon in the tray');

// What can be chosen in the menu, or below one of its items, from top to bottom.
function choices(...below) {
    const tool = Gio.Subprocess.new(['gjs', `${kGnome}/tray.js`, 'items', ...below], Gio.SubprocessFlags.STDOUT_PIPE);
    return tool.communicate_utf8(null, null)[1].trim().split('\n').filter(line => !line.startsWith('(')).map(line => line.replace(/\*$/, ''));
}

function goTo(items, name, downs) {
    const at = items.indexOf(name);
    if (at < 0)
        fail(`the menu has no ${name} to choose, but ${items.join('; ')}`);
    for (let i = 0; i < at + downs; i++)
        mouse('key', 'Down');
}

if (what === 'click') {
    click(thing(...names));
} else if (what === 'box') {
    const place = thing(...names);
    print([place.x, place.y, place.width, place.height].join(' '));
} else if (what === 'icon') {
    click(icon());
} else if (what === 'tray') {
    const [first, second] = names;
    const top = choices(), below = second ? choices(first) : [];
    click(icon(), 3);
    pause(400); // Until it is open.
    goTo(top, first, 1);
    if (second) {
        mouse('key', 'Right'); // Which also goes to the first one there.
        pause(300);
        goTo(below, second, 0);
    }
    mouse('key', 'Return');
} else if (what === 'shown') {
    const [program, text] = names;
    settled(() => {
        let place = null;
        find(program, node => node.get_name()?.startsWith(text) && visible(node) && (place = box(node)) !== null);
        return place;
    }, `text "${text}" of ${program}`);
} else {
    fail(`mouse.js cannot ${what}`);
}
