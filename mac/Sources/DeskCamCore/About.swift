import Foundation

/// What the About dialog says. The words are those of docs/about.md, for both apps; a test compares them.
public enum About {
    public static let text = "DeskCam turns one window or monitor into a live picture for your calls. "
        + "On Windows, it is a webcam that your call apps can use. "
        + "On the Mac, it shows a preview and can send the picture to DeskCam on your Windows PC."
    public static let page = URL(string: "https://cv.princerehman.com/DeskCam/")!
}
