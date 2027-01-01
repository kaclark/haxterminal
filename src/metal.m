// SPDX-License-Identifier: GPL-3.0-or-later
#include "app.h"
#include "frames.h"
#import <gdk/quartz/gdkquartz-cocoa-access.h>
#import <Metal/Metal.h>
#import <QuartzCore/QuartzCore.h>

// One layer per pane. The view never takes focus or intercepts GTK input.
@interface HaxMetalView : NSView
@property(nonatomic, strong) id<MTLCommandQueue> queue;
@property(nonatomic, strong) id<MTLRenderPipelineState> pipeline;
@property(nonatomic, strong) id<MTLTexture> upload;
@property(nonatomic, strong) id<MTLCommandBuffer> uploadReader;
@property(nonatomic) guint64 uploadSerial;
@end

@implementation HaxMetalView
- (NSView *)hitTest:(NSPoint)point { (void)point; return nil; }
- (BOOL)acceptsFirstResponder { return NO; }
@end

static HaxMetalView *create_view(void) {
    id<MTLDevice> device = MTLCreateSystemDefaultDevice();
    if (!device) return nil;
    NSString *shader =
        @"#include <metal_stdlib>\n"
         "using namespace metal;\n"
         "struct Out { float4 position [[position]]; float2 uv; };\n"
         "vertex Out place(uint i [[vertex_id]], constant float4 &crop [[buffer(0)]]) {"
         "  float2 p = float2(i == 1 ? 2 : 0, i == 2 ? 2 : 0);"
         "  return {float4(p * float2(2,-2) + float2(-1,1), 0, 1), crop.xy + p * crop.zw};"
         "}\n"
         "fragment half4 pixel(Out v [[stage_in]], texture2d<half> image [[texture(0)]]) {"
         "  constexpr sampler s(filter::linear, address::clamp_to_edge);"
         "  return image.sample(s, v.uv);"
         "}";
    NSError *error = nil;
    id<MTLLibrary> library = [device newLibraryWithSource:shader options:nil error:&error];
    if (!library) { g_warning("Metal shader: %s", error.localizedDescription.UTF8String); return nil; }
    MTLRenderPipelineDescriptor *desc = [MTLRenderPipelineDescriptor new];
    desc.vertexFunction = [library newFunctionWithName:@"place"];
    desc.fragmentFunction = [library newFunctionWithName:@"pixel"];
    desc.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
    HaxMetalView *view = [[HaxMetalView alloc] initWithFrame:NSZeroRect];
    view.pipeline = [device newRenderPipelineStateWithDescriptor:desc error:&error];
    view.queue = [device newCommandQueue];
    if (!view.pipeline || !view.queue) return nil;
    CAMetalLayer *layer = [CAMetalLayer layer];
    layer.device = device;
    layer.pixelFormat = MTLPixelFormatBGRA8Unorm;
    layer.opaque = NO; // Cairo ARGB32 on little endian is premultiplied BGRA.
    view.layer = layer;
    view.wantsLayer = YES;
    return view;
}

static id<MTLTexture> texture(HaxMetalView *view, Image *im, id<MTLCommandBuffer> command) {
    id<MTLDevice> device = view.queue.device;
    cairo_surface_t *surface = im->surface;
    int w = cairo_image_surface_get_width(surface), h = cairo_image_surface_get_height(surface);
    int stride = cairo_image_surface_get_stride(surface);
    cairo_surface_flush(surface);
    void *data = cairo_image_surface_get_data(surface);
    MTLTextureDescriptor *desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                 width:w height:h mipmapped:NO];
    desc.usage = MTLTextureUsageShaderRead;
    if (im->shared && device.hasUnifiedMemory &&
        !(stride % [device minimumLinearTextureAlignmentForPixelFormat:desc.pixelFormat])) {
        // Only validated POSIX mappings have page-aligned storage of this length.
        desc.storageMode = MTLStorageModeShared;
        id<MTLBuffer> buffer = [device newBufferWithBytesNoCopy:data length:frame_allocation((size_t)stride*h)
                                          options:MTLResourceStorageModeShared deallocator:nil];
        id<MTLTexture> direct = [buffer newTextureWithDescriptor:desc offset:0 bytesPerRow:stride];
        if (direct) {
            // Hold the producer's exact ticket until both the GPU and any
            // screenshot readers have finished, even if this pane closes.
            cairo_surface_reference(surface);
            [command addCompletedHandler:^(id<MTLCommandBuffer> done) {
                (void)done;
                cairo_surface_destroy(surface);
            }];
            return direct;
        }
    }
    // Ordinary Kitty images and devices without linear shared textures.
    if (!view.upload || view.upload.width != (NSUInteger)w || view.upload.height != (NSUInteger)h) {
        view.upload = [device newTextureWithDescriptor:desc];
        view.uploadSerial = 0;
        view.uploadReader = nil;
    }
    if (view.uploadSerial != im->serial) {
        [view.uploadReader waitUntilCompleted];
        [view.upload replaceRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0
                        withBytes:data bytesPerRow:stride];
        view.uploadSerial = im->serial;
    }
    view.uploadReader = command;
    return view.upload;
}

bool metal_present(Pane *p, GtkWidget *widget, Image *im, int x, int y, int w, int h) {
    @autoreleasepool {
        int ox, oy;
        if (!gtk_widget_get_mapped(widget) ||
            !gtk_widget_translate_coordinates(widget, app.window, 0, 0, &ox, &oy)) return false;
        NSWindow *window = gdk_quartz_window_get_nswindow(gtk_widget_get_window(app.window));
        NSView *root = window.contentView;
        NSRect pane = NSMakeRect(ox, oy, gtk_widget_get_allocated_width(widget), gtk_widget_get_allocated_height(widget));
        NSRect image = NSMakeRect(ox+x, oy+y, w, h);
        NSRect frame = NSIntersectionRect(NSIntersectionRect(image, pane), root.bounds);
        if (NSIsEmptyRect(frame)) return false;
        float crop[] = {(frame.origin.x-image.origin.x)/w, (frame.origin.y-image.origin.y)/h,
                        frame.size.width/w, frame.size.height/h};
        if (!root.isFlipped) frame.origin.y = NSHeight(root.bounds) - NSMaxY(frame);
        HaxMetalView *view = (__bridge HaxMetalView *)p->metal_view;
        if (!view) {
            view = create_view();
            if (!view) return false;
            p->metal_view = (__bridge_retained void *)view;
        }
        CAMetalLayer *layer = (CAMetalLayer *)view.layer;
        CGFloat scale = window.backingScaleFactor;
        CGSize size = CGSizeMake(frame.size.width*scale, frame.size.height*scale);
        [CATransaction begin];
        [CATransaction setDisableActions:YES];
        if (view.superview != root) [root addSubview:view];
        if (!NSEqualRects(view.frame, frame)) view.frame = frame;
        if (layer.contentsScale != scale) layer.contentsScale = scale;
        if (!CGSizeEqualToSize(layer.drawableSize, size)) layer.drawableSize = size;
        [CATransaction commit];

        id<CAMetalDrawable> drawable = [layer nextDrawable];
        id<MTLCommandBuffer> command = [view.queue commandBuffer];
        if (!drawable || !command) return false;
        MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
        pass.colorAttachments[0].texture = drawable.texture;
        pass.colorAttachments[0].loadAction = MTLLoadActionDontCare;
        pass.colorAttachments[0].storeAction = MTLStoreActionStore;
        id<MTLRenderCommandEncoder> enc = [command renderCommandEncoderWithDescriptor:pass];
        if (!enc) return false;
        id<MTLTexture> source = texture(view, im, command);
        if (!source) { [enc endEncoding]; return false; }
        [enc setRenderPipelineState:view.pipeline];
        [enc setVertexBytes:crop length:sizeof crop atIndex:0];
        [enc setFragmentTexture:source atIndex:0];
        [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
        [enc endEncoding];
        [command presentDrawable:drawable];
        [command commit];
        view.hidden = NO;
        if (!p->gpu_name) p->gpu_name = g_strdup_printf("Metal (%s)", layer.device.name.UTF8String);
        return true;
    }
}

void metal_hide(Pane *p) {
    HaxMetalView *view = (__bridge HaxMetalView *)p->metal_view;
    view.hidden = YES;
    view.upload = nil;
    view.uploadReader = nil;
    g_clear_pointer(&p->gpu_name, g_free);
}

void metal_free(Pane *p) {
    HaxMetalView *view = (__bridge_transfer HaxMetalView *)p->metal_view;
    [view removeFromSuperview];
    p->metal_view = NULL;
}
