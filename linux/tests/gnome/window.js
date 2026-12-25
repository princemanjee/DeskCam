// A real window for gnome_tests, with a title bar, round corners and a shadow: all red above, one other colour below.
//   gjs window.js <title> <width> <height>
// It says "ready" once it is there, and does what it reads, a line each:
//   size <width> <height>    colour <css colour>    minimise    close
imports.gi.versions.Gdk = '4.0';
imports.gi.versions.Gtk = '4.0';
const {Gdk, Gio, GioUnix, GLib, Gtk} = imports.gi;

const [title, width, height] = ARGV;
const loop = new GLib.MainLoop(null, false);
Gtk.init();

const css = new Gtk.CssProvider();
const colour = name => css.load_from_string(
    `headerbar, headerbar:backdrop { background: #ff0000; box-shadow: none; border: none; min-height: 40px; }
     headerbar * { opacity: 0; }
     window > box { background: ${name}; }`);
colour('#0000ff');
Gtk.StyleContext.add_provider_for_display(Gdk.Display.get_default(), css, Gtk.STYLE_PROVIDER_PRIORITY_USER);

const window = new Gtk.Window({title, default_width: Number(width), default_height: Number(height)});
window.set_titlebar(new Gtk.HeaderBar());
window.set_child(new Gtk.Box());
window.connect('close-request', () => { loop.quit(); return false; });

const input = new Gio.DataInputStream({base_stream: new GioUnix.InputStream({fd: 0})});
const next = () => input.read_line_async(GLib.PRIORITY_DEFAULT, null, (_, result) => {
    const line = input.read_line_finish_utf8(result)[0];
    if (line === null)
        return window.close();
    const [what, ...rest] = line.split(' ');
    if (what === 'size')
        window.set_default_size(Number(rest[0]), Number(rest[1]));
    else if (what === 'colour')
        colour(rest[0]);
    else if (what === 'minimise')
        window.minimize();
    else if (what === 'close')
        window.close();
    next();
});
next();

window.connect('map', () => GLib.timeout_add(GLib.PRIORITY_DEFAULT, 300, () => {
    print('ready');
    return GLib.SOURCE_REMOVE;
}));
window.present();
loop.run();
