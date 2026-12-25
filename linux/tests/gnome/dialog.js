// The user in front of GNOME's own dialog for sharing the screen, for gnome_tests and desktop_tests: by its accessible
// names, and with the keyboard where the dialog wants that.
//   gjs dialog.js window <title>    gjs dialog.js monitor    gjs dialog.js cancel
// It says who asks, in the words of the dialog.
imports.searchPath.unshift(imports.gi.GLib.path_get_dirname(imports.system.programInvocationName));
const {User, all, is, key, TAB, SPACE, SHIFT} = imports.user;
const {Atspi} = imports.gi;

const [what, title] = ARGV;
const user = new User('portal-gnome');

user.wait('frame', 'Share Screen');
key(SHIFT); // The first key brings the keyboard, and without one no window is the active one.
user.wait('frame', 'Share Screen', is(Atspi.StateType.ACTIVE));
const question = [...all(user.find('frame', 'Share Screen'))].find(n => n.get_role_name() === 'label' && n.get_name().includes('share'));
print(question?.get_name() ?? '');

if (what === 'cancel') {
    user.press('button', 'Cancel');
} else {
    if (what === 'window') {
        user.press('page tab', 'Window');
        user.wait('list item', title);
        for (let i = 0; i < 12 && !is(Atspi.StateType.FOCUSED)(user.wait('list item', title)); i++)
            key(TAB);
        key(SPACE);
        user.wait('list item', title, is(Atspi.StateType.SELECTED));
    } else {
        user.press('page tab', 'Display');
        if (!is(Atspi.StateType.PRESSED)(user.wait('toggle button'))) // The only monitor is picked already.
            user.press('toggle button');
    }
    user.press('button', 'Share');
}
