// The user in front of Plasma's own dialog for sharing the screen, for desktop_tests, by its accessible names.
//   gjs dialog.js window <title>    gjs dialog.js monitor    gjs dialog.js cancel
// It says who asks, in the words of the dialog.
imports.searchPath.unshift(`${imports.gi.GLib.path_get_dirname(imports.system.programInvocationName)}/../gnome`);
const {User, all, fail, pause, until} = imports.user;

const [what, title] = ARGV;
const user = new User('portal-kde');
const question = () => {
    try {
        return user.find('heading')?.get_name() ?? '';
    } catch {
        return ''; // It went away while it was looked at.
    }
};
if (!until(question, 200))
    fail('Plasma shows no dialog');
print(question());
if (what === 'cancel') {
    // It has no button for that: it is closed, as by the cross in its title bar.
    const {Gio, GLib} = imports.gi;
    const here = GLib.path_get_dirname(imports.system.programInvocationName);
    Gio.Subprocess.new(['sh', `${here}/window.sh`, user.find('frame').get_name(), 'w.closeWindow()'], Gio.SubprocessFlags.NONE).wait(null);
} else {
    // One that is picked is shared at once, as only one is asked for.
    user.press('button', what === 'window' ? title : 'Virtual-0');
}
if (!until(() => !question()))
    fail(`the dialog stays: ${[...all(user.find('frame'))].filter(n => n.get_role_name() === 'button').map(n => n.get_name()).join('; ')}`);
