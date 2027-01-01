#pragma once

#include <QDrag>
#include <QWindow>
#include <QUrl>
#include <functional>

// AppKit calls the writer on its background promise queue after a drop.
using MacPromiseWriter = std::function<QString(int, const QString &)>;
using MacDragURL = std::function<QUrl(int)>;
Qt::DropAction executeMacVirtualFileDrag(QDrag &drag, QWindow &window, const QStringList &names,
                                         const QByteArray &token,
                                         MacPromiseWriter write, MacDragURL localURL);

#ifdef __OBJC__
@class NSFilePromiseProvider, NSPasteboardItem, NSPasteboard;
NSPasteboardItem *macDragItem(NSFilePromiseProvider *provider, NSPasteboard *board);
NSFilePromiseProvider *macVirtualFilePromise(const QString &name, int index, const QByteArray &token,
                                             MacPromiseWriter write, MacDragURL localURL);
#endif
