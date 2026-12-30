#include <utility>
#include "MacVirtualFileDrag.h"

#include <QEventLoop>
#include <QUrl>
#include <QWindow>
#import <AppKit/AppKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

static NSString *const F4SessionType = @"com.trolltech.anymime.application--x-f4-drag-session";

// The promise owns its writer for the complete pasteboard lifetime, including
// requests arriving after the dragging session's endedAtPoint callback.
@interface F4FilePromise : NSFilePromiseProvider <NSFilePromiseProviderDelegate, NSPasteboardItemDataProvider> {
@public
    MacPromiseWriter writeFile;
    MacDragURL resolveURL;
    int index;
    QString name;
    QByteArray token;
}
@end

@implementation F4FilePromise
- (NSArray<NSPasteboardType> *)writableTypesForPasteboard:(NSPasteboard *)board
{
    NSArray *types = [super writableTypesForPasteboard:board];
    if (resolveURL) types = [types arrayByAddingObject:NSPasteboardTypeFileURL];
    return token.isEmpty() ? types : [types arrayByAddingObject:F4SessionType];
}
// URL-only receivers can request a local copy. Advertising the type
// must not itself start a download during an internal drag.
- (NSPasteboardWritingOptions)writingOptionsForType:(NSPasteboardType)type pasteboard:(NSPasteboard *)board
{
    if ([type isEqualToString:NSPasteboardTypeFileURL]) return NSPasteboardWritingPromised;
    return [super writingOptionsForType:type pasteboard:board];
}
- (void)pasteboard:(NSPasteboard *)board item:(NSPasteboardItem *)item provideDataForType:(NSPasteboardType)type
{
    id data = [self pasteboardPropertyListForType:type];
    if ([data isKindOfClass:NSData.class]) [item setData:data forType:type];
    else if ([data isKindOfClass:NSString.class]) [item setString:data forType:type];
    else if (data) [item setPropertyList:data forType:type];
}
- (id)pasteboardPropertyListForType:(NSPasteboardType)type
{
    if ([type isEqualToString:F4SessionType]) return token.toNSData();
    if ([type isEqualToString:NSPasteboardTypeFileURL] && resolveURL) {
        const auto url = resolveURL(index);
        return url.isLocalFile() ? url.toNSURL().absoluteString : nil;
    }
    return [super pasteboardPropertyListForType:type];
}
- (NSString *)filePromiseProvider:(NSFilePromiseProvider *)provider fileNameForType:(NSString *)type
{
    return name.toNSString();
}
- (NSOperationQueue *)operationQueueForFilePromiseProvider:(NSFilePromiseProvider *)provider
{
    static NSOperationQueue *queue = [[NSOperationQueue alloc] init];
    return queue;
}
- (void)filePromiseProvider:(NSFilePromiseProvider *)provider writePromiseToURL:(NSURL *)url
          completionHandler:(void (^)(NSError *))completion
{
    const QString error = writeFile(index, QUrl::fromNSURL(url).toLocalFile());
    completion(error.isEmpty() ? nil : [NSError errorWithDomain:NSCocoaErrorDomain
        code:NSFileWriteUnknownError userInfo:@{NSLocalizedDescriptionKey:error.toNSString()}]);
}
@end

@interface F4VirtualDragSource : NSObject <NSDraggingSource> {
@public
    QEventLoop *loop;
    NSDragOperation result;
    NSView<NSDraggingSource> *sourceView;
}
@end

@implementation F4VirtualDragSource
- (NSDragOperation)draggingSession:(NSDraggingSession *)session
 sourceOperationMaskForDraggingContext:(NSDraggingContext)context
{
    return NSDragOperationCopy;
}
- (void)draggingSession:(NSDraggingSession *)session endedAtPoint:(NSPoint)point
              operation:(NSDragOperation)operation
{
    // Cocoa consumes the button release during drag tracking. Let the Qt
    // source view synchronize its button state, as for a regular QDrag.
    if ([sourceView respondsToSelector:_cmd])
        [sourceView draggingSession:session endedAtPoint:point operation:operation];
    result = operation;
    if (loop) loop->quit();
}
@end

NSFilePromiseProvider *macVirtualFilePromise(const QString &name, int index, const QByteArray &token,
                                             MacPromiseWriter write, MacDragURL localURL)
{
    UTType *type = [UTType typeWithFilenameExtension:name.toNSString().pathExtension conformingToType:UTTypeData];
    auto *promise = [F4FilePromise alloc];
    auto *item = [[promise initWithFileType:(type ?: UTTypeData).identifier delegate:promise] autorelease];
    item->name = name;
    item->index = index;
    item->token = token;
    item->writeFile = std::move(write);
    item->resolveURL = std::move(localURL);
    return item;
}

// NSFilePromiseProvider alone advertises a deferred file URL but AppKit
// does not call its writer for that extra type. Register it explicitly.
NSPasteboardItem *macDragItem(NSFilePromiseProvider *provider, NSPasteboard *board)
{
    NSPasteboardItem *item = [[[NSPasteboardItem alloc] init] autorelease];
    for (NSString *type in [provider writableTypesForPasteboard:board]) {
        if ([provider writingOptionsForType:type pasteboard:board] & NSPasteboardWritingPromised) {
            [item setDataProvider:(F4FilePromise *)provider forTypes:@[type]];
        } else {
            [(F4FilePromise *)provider pasteboard:board item:item provideDataForType:type];
        }
    }
    return item;
}

Qt::DropAction executeMacVirtualFileDrag(QDrag &drag, QWindow &window, const QStringList &names,
                                         const QByteArray &token,
                                         MacPromiseWriter write, MacDragURL localURL)
{
    NSView *view = reinterpret_cast<NSView *>(window.winId());
    NSEvent *event = NSApp.currentEvent;
    if (!view.window || !event || !(NSEvent.pressedMouseButtons & 1))
        return Qt::IgnoreAction;
    auto *source = [[F4VirtualDragSource alloc] init];
    source->sourceView = (NSView<NSDraggingSource> *)view;
    QEventLoop loop;
    source->loop = &loop;
    const auto pixmap = drag.pixmap();
    CGImageRef cg = pixmap.toImage().toCGImage();
    const auto size = pixmap.deviceIndependentSize();
    auto *image = [[[NSImage alloc] initWithCGImage:cg size:NSMakeSize(size.width(), size.height())] autorelease];
    CGImageRelease(cg);
    const auto point = [view convertPoint:view.window.mouseLocationOutsideOfEventStream fromView:nil];
    const NSRect frame = NSMakeRect(point.x - drag.hotSpot().x(),
        point.y - (view.isFlipped ? drag.hotSpot().y() : size.height() - drag.hotSpot().y()),
        size.width(), size.height());
    auto *items = [NSMutableArray arrayWithCapacity:names.size()];
    auto *board = [NSPasteboard pasteboardWithName:NSPasteboardNameDrag];
    for (int i = 0; i < names.size(); ++i) {
        auto *item = macVirtualFilePromise(names[i], i, i == 0 ? token : QByteArray{}, write, localURL);
        auto *dragItem = [[[NSDraggingItem alloc] initWithPasteboardWriter:macDragItem(item, board)] autorelease];
        [dragItem setDraggingFrame:frame contents:i == 0 ? image : nil];
        [items addObject:dragItem];
    }
    [view beginDraggingSessionWithItems:items event:event source:source];
    loop.exec();
    source->loop = nullptr;
    auto action = source->result == NSDragOperationNone ? Qt::IgnoreAction : Qt::CopyAction;
    [source release];
    return action;
}
