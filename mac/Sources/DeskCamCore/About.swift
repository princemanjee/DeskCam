import Foundation

/// What the About dialog says. The words are those of docs/about.md, for all three apps; a test in each compares them.
public enum About {
    public static let text = "DeskCam turns one window, monitor or camera into a live picture for your calls. "
        + "On Windows and Linux, it is a webcam that your call apps can use. "
        + "On the Mac, it shows the picture in a preview. "
        + "Every computer of yours that runs DeskCam can send its picture to the others and show theirs."
    public static let page = URL(string: "https://cv.princerehman.com/DeskCam/")!
}
