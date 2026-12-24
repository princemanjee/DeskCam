import CoreImage
import CoreVideo

/// Draws the visible part of a captured surface into a finished frame, on the GPU.
final class Composer {
    let size: FrameSize
    // No colour management: capture delivers sRGB values and they go out unchanged, only as BT.709 YCbCr.
    private let context = CIContext(options: [.workingColorSpace: NSNull(), .cacheIntermediates: false])
    private let pool: CVPixelBufferPool

    init(size: FrameSize) {
        self.size = size
        let attributes: [CFString: Any] = [
            kCVPixelBufferPixelFormatTypeKey: kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange,
            kCVPixelBufferWidthKey: size.width,
            kCVPixelBufferHeightKey: size.height,
            kCVPixelBufferIOSurfacePropertiesKey: [:] as CFDictionary,
            kCVPixelBufferMetalCompatibilityKey: true,
        ]
        var made: CVPixelBufferPool?
        CVPixelBufferPoolCreate(nil, nil, attributes as CFDictionary, &made)
        pool = made!
    }

    /// A new frame showing `visible` (pixels, y down) of the surface, or black.
    func compose(_ surface: CVPixelBuffer?, visible: CGRect) -> CVPixelBuffer? {
        var made: CVPixelBuffer?
        guard CVPixelBufferPoolCreatePixelBuffer(nil, pool, &made) == kCVReturnSuccess, let frame = made else { return nil }
        for (key, value) in [
            (kCVImageBufferYCbCrMatrixKey, kCVImageBufferYCbCrMatrix_ITU_R_709_2),
            (kCVImageBufferColorPrimariesKey, kCVImageBufferColorPrimaries_ITU_R_709_2),
            (kCVImageBufferTransferFunctionKey, kCVImageBufferTransferFunction_ITU_R_709_2),
        ] {
            CVBufferSetAttachment(frame, key, value, .shouldPropagate)
        }

        let whole = CGRect(x: 0, y: 0, width: size.width, height: size.height)
        var image = CIImage(color: .black).cropped(to: whole)
        if let surface, !visible.isEmpty {
            let place = fit(visible.size, into: size)
            // Core Image counts y from the bottom.
            let from = CGRect(x: visible.minX, y: CGFloat(CVPixelBufferGetHeight(surface)) - visible.maxY,
                              width: visible.width, height: visible.height)
            let to = CGRect(x: place.minX, y: whole.height - place.maxY, width: place.width, height: place.height)
            let transform = CGAffineTransform(translationX: -from.minX, y: -from.minY)
                .concatenating(CGAffineTransform(scaleX: to.width / from.width, y: to.height / from.height))
                .concatenating(CGAffineTransform(translationX: to.minX, y: to.minY))
            image = CIImage(cvPixelBuffer: surface, options: [.colorSpace: NSNull()])
                .cropped(to: from)
                .clampedToExtent() // so nothing outside the visible part is blended into its edges
                .transformed(by: transform, highQualityDownsample: true)
                .cropped(to: to)
                .composited(over: image)
        }
        context.render(image, to: frame, bounds: whole, colorSpace: nil)
        return frame
    }
}
