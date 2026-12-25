// The user in front of DeskCam's own list on X11, for desktop_tests.
//   gjs list.js <title>        opens the list, selects this one and uses it
imports.searchPath.unshift(imports.gi.GLib.path_get_dirname(imports.system.programInvocationName));
const {User, all, fail, pause} = imports.user;

const [title] = ARGV;
const user = new User('DeskCam');
user.press('button', 'Choose window or monitor...');
const list = user.wait('list', 'Monitors and windows');
let at = -1;
for (let i = 0; i < 60 && at < 0; i++) {
    at = [...Array(list.get_child_count()).keys()].findIndex(n => list.get_child_at_index(n)?.get_name() === title);
    pause(50);
}
if (at < 0)
    fail(`the list has no "${title}", but ${[...all(list)].map(n => n.get_name()).join('; ')}`);
list.get_selection_iface().select_child(at);
user.press('button', 'Use this source');
