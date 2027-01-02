#include "mac.h"
#include <QColorSpace>
#import <Foundation/Foundation.h>
#import <Social/Social.h>
#import <ApplicationServices/ApplicationServices.h>
#import <AppKit/NSSharingService.h>
#import <Cocoa/Cocoa.h>
#import <sys/mount.h>
#import <objc/runtime.h>
#import <IOKit/IOBSD.h>
#import <IOKit/usb/IOUSBLib.h>
#import <IOKit/storage/IOMedia.h>
#import <IOKit/storage/IOBlockStorageDevice.h>

/*
    NO AppDelegate OF OUR OWN. There was one here, installed by main() with
    [NSApp setDelegate:], whose only method was applicationSupportsSecureRestorableState
    (to silence AppKit's secure-coding warning). Setting it REPLACED Qt's
    QCocoaApplicationDelegate, which is what connects AppKit to Qt: with it gone, a quit
    from the Dock, at logout or at shutdown asked a delegate with no
    applicationShouldTerminate, so AppKit called exit() at once -- MW::closeEvent never
    ran (no picks prompt, no Develop-edit flush, no cache saves, worker threads left
    running into static destruction: the crash-on-quit reports of 2026-09-24). It also
    disconnected openFiles (files dropped on the Dock icon), Dock-icon reopen and the
    Dock menu. Qt 6.11's own delegate already answers the secure-restorable-state
    question (qcocoaapplicationdelegate.mm), so nothing is lost by leaving it in place.
    If Winnow ever needs its own delegate methods, set the delegate BEFORE QApplication
    is constructed: Qt then keeps it as its reflectionDelegate and forwards to it.
*/

/*
    macOS auto-appends system items to whatever menu AppKit identifies as the
    Edit menu: "Start Dictation" and "Emoji & Symbols" (long-standing), plus
    "Writing Tools" and "Autofill" (Sequoia). AppKit honours a registered
    default to suppress Dictation; it must be told before the menu is built, so
    call this at the very top of main(), before QApplication. "Emoji & Symbols"
    is left in place (NSDisabledCharacterPaletteMenuItem is intentionally not
    set). Writing Tools and Autofill have no defaults switch and are removed at
    runtime by stripEditMenuExtras().
*/
void Mac::disableExtraEditMenuItems() {
    [[NSUserDefaults standardUserDefaults] registerDefaults:@{
        @"NSDisabledDictationMenuItem" : @YES,
    }];
}

/*
    Writing Tools and Autofill have no defaults switch, so they are stripped at
    runtime. Rather than wrap Qt's own NSMenuDelegate on the Edit menu (Qt
    installs and relies on it, and may rebuild the native menu), observe
    NSMenuDidBeginTrackingNotification app-wide and remove the offending items
    from whichever menu is opening, just before it is drawn. This survives Qt
    rebuilding the menu and never disturbs Qt's delegate.

    The two items are matched by action selector with a localized-title
    fallback (Autofill is a titled submenu with no action of its own). Set the
    env var WINNOW_DUMP_EDITMENU=1 to log each opening menu's item titles and
    actions, which is how the match below can be confirmed or extended.
*/
static BOOL itemIsSystemExtra(NSMenuItem *item) {
    if (item.action == NSSelectorFromString(@"showWritingTools:")) return YES;
    NSString *lower = item.title.lowercaseString;
    if (lower.length) {
        if ([lower containsString:@"writing tools"]) return YES;
        if ([lower containsString:@"autofill"]) return YES;
        if ([lower containsString:@"auto-fill"]) return YES;
    }
    return NO;
}

static void stripSystemEditItems(NSMenu *menu) {
    if (!menu) return;
    if (getenv("WINNOW_DUMP_EDITMENU")) {
        NSLog(@"[EditMenu] menu '%@' opened, %ld items", menu.title,
              (long)menu.numberOfItems);
        for (NSMenuItem *item in menu.itemArray)
            NSLog(@"[EditMenu]   '%@' action=%@",
                  item.title, NSStringFromSelector(item.action));
    }
    /* copy: removeItem mutates the menu we are iterating */
    NSArray<NSMenuItem *> *items = [[menu.itemArray copy] autorelease];
    for (NSMenuItem *item in items) {
        if (itemIsSystemExtra(item)) [menu removeItem:item];
    }
    /* drop any separator left dangling at the trailing edge */
    while (menu.numberOfItems > 0 && menu.itemArray.lastObject.isSeparatorItem)
        [menu removeItemAtIndex:menu.numberOfItems - 1];
}

@interface WinnowEditMenuStripper : NSObject
+ (instancetype)shared;
- (void)menuBeganTracking:(NSNotification *)note;
@end

@implementation WinnowEditMenuStripper
+ (instancetype)shared {
    static WinnowEditMenuStripper *s = nil;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ s = [[WinnowEditMenuStripper alloc] init]; });
    return s;
}
- (void)menuBeganTracking:(NSNotification *)note {
    /* The notification fires for the menu-bar root menu, not the Edit submenu.
       Reach into the submenu titled "Edit" and strip there. */
    NSMenu *bar = (NSMenu *)note.object;
    for (NSMenuItem *top in bar.itemArray) {
        if ([top.title isEqualToString:@"Edit"] && top.submenu) {
            stripSystemEditItems(top.submenu);
            break;
        }
    }
}
@end

void Mac::stripEditMenuExtras() {
    [[NSNotificationCenter defaultCenter]
        addObserver:[WinnowEditMenuStripper shared]
           selector:@selector(menuBeganTracking:)
               name:NSMenuDidBeginTrackingNotification
             object:nil];
}

@interface SharingDelegate : NSObject<NSSharingServicePickerDelegate>
@end

@implementation SharingDelegate
- (void)sharingServicePicker:(NSSharingServicePicker *)sharingServicePicker didChooseSharingService:(NSSharingService *)service {
    NSLog(@"Sharing service chosen: %@", service);
}
@end

void Mac::availableMemory()
{
    if (G::isLogger) G::log("Mac::availableMemory");
    vm_size_t page_size = 0;
    mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
    vm_statistics64_data_t vm_stats{};
    kern_return_t kr1 = host_page_size(mach_host_self(), &page_size);
    kern_return_t kr2 = host_statistics64(mach_host_self(),
                                          HOST_VM_INFO64,
                                          (host_info64_t)&vm_stats,
                                          &count);
    if (kr1 == KERN_SUCCESS && kr2 == KERN_SUCCESS) {
        // free + inactive (+ speculative if available in this SDK)
        uint64_t freePages = vm_stats.free_count + vm_stats.inactive_count;
#ifdef __MAC_10_9
        freePages += vm_stats.speculative_count;
#endif
        uint64_t freeBytes = (uint64_t)freePages * (uint64_t)page_size;
        G::availableMemoryMB = static_cast<quint32>(freeBytes / (1024ull * 1024ull));
    }
    // if (G::isLogger)
    //   G::log("Mac::availableMemory");
    // vm_size_t page_size;
    // mach_port_t mach_port;
    // mach_msg_type_number_t count;
    // vm_statistics64_data_t vm_stats;

    // mach_port = mach_host_self();
    // count = sizeof(vm_stats) / sizeof(natural_t);
    // if (KERN_SUCCESS == host_page_size(mach_port, &page_size) &&
    //     KERN_SUCCESS == host_statistics64(mach_port, HOST_VM_INFO,
    //     (host_info64_t)&vm_stats, &count))
    // {
    //     long long free_memory = (int64_t)vm_stats.free_count * (int64_t)page_size;
    //     G::availableMemoryMB = static_cast<quint32>(free_memory / (1024 * 1024));
    // }
}

qint64 Mac::getResidentMemoryUsageBytes()
{
  if (G::isLogger)
    G::log("Mac::getResidentMemoryUsageBytes");
  struct task_basic_info info;
    mach_msg_type_number_t size = TASK_BASIC_INFO_COUNT;
    kern_return_t kr = task_info(mach_task_self(),
                                 TASK_BASIC_INFO,
                                 (task_info_t)&info,
                                 &size);
    if (kr != KERN_SUCCESS) return -1;
    return static_cast<qint64>(info.resident_size);
}

static inline uint64_t pageSizeBytes() {
    vm_size_t ps = 0;
    host_page_size(mach_host_self(), &ps);
    return (uint64_t)ps;
}

uint64_t Mac::totalMemoryMB() {
    uint64_t bytes = 0; size_t sz = sizeof(bytes);
    if (sysctlbyname("hw.memsize", &bytes, &sz, nullptr, 0) == 0)
        return bytes / (1024ull * 1024ull);
    return 0;
}

uint64_t Mac::processFootprintMB() {
    // 1) Your process's charged footprint (in MB)
    task_vm_info_data_t info{};
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    if (task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&info, &count) == KERN_SUCCESS) {
        // phys_footprint is the number Apple recommends
        return (uint64_t)(info.phys_footprint / (1024ull * 1024ull));
    }
    return 0;
}

// 2) Conservative system-available MB (free + speculative only)
uint64_t Mac::aggressiveAvailMB() {
    mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
    vm_statistics64_data_t vm{};
    if (host_statistics64(mach_host_self(), HOST_VM_INFO64, (host_info64_t)&vm, &count) == KERN_SUCCESS) {
        uint64_t pages = (uint64_t)vm.free_count + vm.inactive_count + vm.speculative_count;
        return (pages * pageSizeBytes()) / (1024ull * 1024ull);
    }
    return 0;
}

// 3) Current memory pressure level (0=normal, 1=warning, 2=critical).
int Mac::memoryPressureLevel() {
    // Use dispatch notifications for rapid backoff; keep this as a fallback heuristic if you like.
    mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
    vm_statistics64_data_t vm{};
    if (host_statistics64(mach_host_self(), HOST_VM_INFO64, (host_info64_t)&vm, &count) != KERN_SUCCESS)
        return 0;
    const uint64_t freeLike = (vm.free_count + vm.inactive_count + vm.speculative_count) * pageSizeBytes();
    if (freeLike < (256ull * 1024ull * 1024ull)) return 2;   // CRITICAL
    if (freeLike < (1024ull * 1024ull * 1024ull)) return 1;  // WARN
    return 0;                                                // NORMAL
}

/* The system's thermal state (NSProcessInfoThermalState): 0 nominal, 1 fair, 2 serious,
   3 critical. autoDevPreviews pauses from serious: the machine is already throttling,
   and speculative renders would only make the user's own work slower. */
int Mac::thermalState() {
    return int([[NSProcessInfo processInfo] thermalState]);
}

// 4) Async pressure notifications (call once during app init)
void Mac::startMemoryPressureMonitor(void (^handler)(int level)) {
    dispatch_source_t src = dispatch_source_create(DISPATCH_SOURCE_TYPE_MEMORYPRESSURE, 0,
        DISPATCH_MEMORYPRESSURE_NORMAL | DISPATCH_MEMORYPRESSURE_WARN | DISPATCH_MEMORYPRESSURE_CRITICAL,
        dispatch_get_main_queue());
    dispatch_source_set_event_handler(src, ^{
        unsigned long data = dispatch_source_get_data(src);
        int level = 0;
        if (data & DISPATCH_MEMORYPRESSURE_CRITICAL) level = 2;
        else if (data & DISPATCH_MEMORYPRESSURE_WARN) level = 1;
        else level = 0;
        handler(level);
    });
    dispatch_resume(src);
}

void Mac::joinAllSpaces(WId wId)
{
/*
    This is required in case the user has set the MacOS docked Winnow app options
    (right click on docked app and choose options) to anything other than all
    desktops.  In that case Qt restoreGeometry was not working if the app last
    location was not on the same desktop assigned in the dock options.  Other
    weird behaviors, like tooltips and dropdowns on wrong monitor are also
    avoided.
*/
    NSView* view = reinterpret_cast<NSView*>(wId);
    NSWindow *myWindow = [view window];
    NSUInteger collectionBehavior;

    // Gets the current collection behavior of the window
    collectionBehavior = [ myWindow collectionBehavior ];

    // Adds the option to make the window visible on all spaces
    collectionBehavior |= NSWindowCollectionBehaviorCanJoinAllSpaces;

    // Sets the new collection behaviour
    [ myWindow setCollectionBehavior: collectionBehavior ];
}

void Mac::setTitleBarColor(WId wId, const QColor &bgColor)
{
/*
    The macOS counterpart of Win::setTitleBarColor (see TitleBar, which calls it for
    every window as it is shown). A transparent title bar shows the NSWindow's own
    background color, which Qt leaves alone for an opaque window: its content view
    covers the rest, so only the title bar takes the color. The window's appearance
    follows the shade so the title text and traffic lights stay readable on it.
*/
    NSView *view = reinterpret_cast<NSView *>(wId);
    NSWindow *window = view.window;
    if (!window || !(window.styleMask & NSWindowStyleMaskTitled)) return;
    // Qt resets this from Qt::NoTitleBarBackgroundHint, which TitleBar::apply also sets
    window.titlebarAppearsTransparent = YES;
    window.backgroundColor = [NSColor colorWithSRGBRed:bgColor.redF()
                                                 green:bgColor.greenF()
                                                  blue:bgColor.blueF()
                                                 alpha:1.0];
    NSAppearanceName name = bgColor.lightness() < 128 ? NSAppearanceNameDarkAqua
                                                      : NSAppearanceNameAqua;
    window.appearance = [NSAppearance appearanceNamed:name];
}

void Mac::setTitleTextVisible(WId wId, bool visible)
{
    // TitleBarStrip puts widgets where the title text would be
    NSWindow *window = reinterpret_cast<NSView *>(wId).window;
    if (!window) return;
    window.titleVisibility = visible ? NSWindowTitleVisible : NSWindowTitleHidden;
}

void Mac::applyCursor(WId wId)
{
/*
    QCocoaWindow::setWindowCursor stores a new cursor, but shows it at once only in the KEY
    window (or a titled utility window). In any other the pointer keeps the shape it had
    until AppKit happens to ask, which over one big view can be never: the photo kept its
    arrow under the color sampler after a click in Sample Details (2026-12-31, Qt 6.11).
    QNSView's cursor is what Qt chose. With another app in front macOS allows no change.
*/
    NSView *view = reinterpret_cast<NSView *>(wId);
    if (!view || !NSApp.active || ![view respondsToSelector:@selector(cursor)]) return;
    id cursor = [view performSelector:@selector(cursor)];
    if ([cursor isKindOfClass:[NSCursor class]]) [static_cast<NSCursor *>(cursor) set];
    else [[NSCursor arrowCursor] set];                  // Qt has none for it
}

void Mac::titleBarDoubleClick(WId wId)
{
/*
    A double click on a TitleBarStrip does what a double click on a real title bar does:
    System Settings > Desktop & Dock > "Double-click a window's title bar to" (Zoom,
    Fill or Minimize; "None" does nothing). Unset means zoom.
*/
    NSWindow *window = reinterpret_cast<NSView *>(wId).window;
    if (!window) return;
    NSString *action =
        [[NSUserDefaults standardUserDefaults] stringForKey:@"AppleActionOnDoubleClick"];
    if ([action isEqualToString:@"None"]) return;
    if ([action isEqualToString:@"Minimize"]) [window performMiniaturize:nil];
    else [window performZoom:nil];
}

int Mac::titleBarButtonsRight(WId wId)
{
    /* The right edge of the close / minimise / zoom buttons, in window points: where
       TitleBarStrip's content may start. 0 if the window has none. */
    NSWindow *window = reinterpret_cast<NSView *>(wId).window;
    if (!window) return 0;
    CGFloat right = 0;
    for (NSWindowButton b : {NSWindowCloseButton, NSWindowMiniaturizeButton,
                             NSWindowZoomButton}) {
        NSButton *btn = [window standardWindowButton:b];
        if (!btn || btn.hidden) continue;
        NSRect r = [btn convertRect:btn.bounds toView:nil];
        right = MAX(right, NSMaxX(r));
    }
    return static_cast<int>(ceil(right));
}

bool Mac::colorSyncIterateCallback(CFDictionaryRef dict, void *data)
{
    ColorSyncIteratorData *iterData = (ColorSyncIteratorData *)data;
    CFStringRef str;
    CFUUIDRef uuid;
    CFBooleanRef iscur;

    if (!CFDictionaryGetValueIfPresent(dict, kColorSyncDeviceClass, (const void**)&str))
    {
        QString msg = "kColorSyncDeviceID failed.";
        G::issue("Warning", msg, "Mac::colorSyncIterateCallback");
        return true;
    }
    if (!CFEqual(str, kColorSyncDisplayDeviceClass))
    {
        return true;
    }
    if (!CFDictionaryGetValueIfPresent(dict, kColorSyncDeviceID, (const void**)&uuid))
    {
        QString msg = "kColorSyncDeviceID failed.";
        G::issue("Warning", msg, "Mac::colorSyncIterateCallback");
        return true;
    }
    if (!CFEqual(uuid, iterData->dispuuid))
    {
        return true;
    }
    if (!CFDictionaryGetValueIfPresent(dict, kColorSyncDeviceProfileIsCurrent, (const void**)&iscur))
    {
        QString msg = "kColorSyncDeviceProfileIsCurrent failed.";
        G::issue("Warning", msg, "Mac::colorSyncIterateCallback");
        return true;
    }
    if (!CFBooleanGetValue(iscur))
    {
        return true;
    }
    if (!CFDictionaryGetValueIfPresent(dict, kColorSyncDeviceProfileURL, (const void**)&(iterData->url)))
    {
        QString msg = "Could not get current profile URL.";
        G::issue("Warning", msg, "Mac::colorSyncIterateCallback");
        return true;
    }

    CFRetain(iterData->url);
    return false;
}

QString Mac::getDisplayProfileURL()
{
    if (G::isLogger) G::log("Mac::getDisplayProfileURL");
    ColorSyncIteratorData data;
    data.dispuuid = CGDisplayCreateUUIDFromDisplayID(CGMainDisplayID());
    data.url = nullptr;
    ColorSyncIterateDeviceProfiles(colorSyncIterateCallback, (void *)&data);
    CFRelease(data.dispuuid);
    // can crash after macos in sleep mode
    CFStringRef urlstr;
    if (data.url != nullptr) {
        urlstr = CFURLCopyFileSystemPath(data.url, kCFURLPOSIXPathStyle);
        CFRelease(data.url);  // wakeup crash here - data.url == 0 null pointer argument
        return QString::fromCFString(urlstr);
    }
    // qDebug() << "Mac::getDisplayProfileURL" << QString::fromCFString(urlstr);
    return "";
}

float Mac::getMouseCursorMagnification()
{
    if (G::isLogger) G::log("Mac::getMouseCursorMagnification");
    NSDictionary *dict = [[NSUserDefaults standardUserDefaults] persistentDomainForName:@"com.apple.universalaccess"];
//    float cur_scale = dict[@"mouseDriverCursorSize"]; // returns 1.0 to 4.0
    float cur_scale = [dict[@"mouseDriverCursorSize"] floatValue]; // returns 1.0 to 4.0
    return cur_scale;
}

// The share sheet runs asynchronously: ShareKit generates item previews on a
// later main-queue cycle (writing a PNG via ImageIO). These files compile under
// MRC, so the items, picker and delegate must be retained beyond this function
// or they are freed before that async work runs — ShareKit then reads freed
// image data and crashes with a bus error inside its PNG preview writer.
// Hold them at file scope and release the previous share's objects on reuse.
static NSMutableArray *gSharingItems = nil;
static NSSharingServicePicker *gSharingPicker = nil;
static SharingDelegate *gSharingDelegate = nil;

QString Mac::defaultMailAppId()
{
/*
    Bundle id of the app that opens mailto: links (e.g. "com.apple.mail",
    "com.microsoft.Outlook"), or empty. MW::mailReport scripts only the default mail
    app: driving Mail regardless used whatever account Mail had, or none.
*/
    NSURL *mailto = [NSURL URLWithString:@"mailto:"];
    NSURL *app = [[NSWorkspace sharedWorkspace] URLForApplicationToOpenURL:mailto];
    if (!app) return QString();
    NSString *bundleId = [[NSBundle bundleWithURL:app] bundleIdentifier];
    return bundleId ? QString::fromNSString(bundleId) : QString();
}

void Mac::share(QList<QUrl> &urls, WId wId)
{
    if (G::isLogger) G::log("Mac::share");
    NSView *view = reinterpret_cast<NSView *>(wId);
    if (!view) return;
    NSRect r = [view bounds];
    NSRect rect = NSMakeRect(r.origin.x + r.size.width / 2,
                             r.origin.y + r.size.height / 2,
                             10, 10);

    // Release the objects retained by the previous share before replacing them
    // (the previous share sheet's async work has long since finished).
    [gSharingPicker release];
    [gSharingDelegate release];
    [gSharingItems release];
    gSharingPicker = nil;
    gSharingDelegate = nil;

    // Retained (not autoreleased) so the URLs survive until ShareKit is done.
    gSharingItems = [[NSMutableArray alloc] init];
    for (const auto &url : urls) {
        NSURL *nsFileUrl = url.toNSURL();
        if (nsFileUrl) [gSharingItems addObject:nsFileUrl];
    }
    if ([gSharingItems count] == 0) {
        [gSharingItems release];
        gSharingItems = nil;
        return;
    }

    gSharingDelegate = [[SharingDelegate alloc] init];
    gSharingPicker = [[NSSharingServicePicker alloc] initWithItems:gSharingItems];
    [gSharingPicker setDelegate:gSharingDelegate];
    [gSharingPicker showRelativeToRect:rect ofView:view preferredEdge:NSMaxYEdge];
}

// Helper function to check if a device is a USB storage device
bool isUsbDevice(const QString& bsdName) {
    bool isUsb = false;
    CFMutableDictionaryRef matchingDict = IOServiceMatching(kIOMediaClass);
    if (!matchingDict) return false;

    io_iterator_t iterator;
    if (IOServiceGetMatchingServices(kIOMainPortDefault, matchingDict, &iterator) == KERN_SUCCESS) {
        io_registry_entry_t media;
        while ((media = IOIteratorNext(iterator))) {
            CFTypeRef bsdNameRef = IORegistryEntryCreateCFProperty(media, CFSTR(kIOBSDNameKey), kCFAllocatorDefault, 0);
            if (bsdNameRef && CFGetTypeID(bsdNameRef) == CFStringGetTypeID()) {
                QString mediaBsdName = QString::fromCFString(static_cast<CFStringRef>(bsdNameRef));
                CFRelease(bsdNameRef);

                if (mediaBsdName == bsdName) {
                    io_registry_entry_t parent;
                    if (IORegistryEntryGetParentEntry(media, kIOServicePlane, &parent) == KERN_SUCCESS) {
                        if (IOObjectConformsTo(parent, kIOUSBDeviceClassName)) {
                            isUsb = true;
                        }
                        IOObjectRelease(parent);
                    }
                }
            }
            if (bsdNameRef) CFRelease(bsdNameRef);
            IOObjectRelease(media);
            if (isUsb) break;
        }
        IOObjectRelease(iterator);
    }
    return isUsb;
}


QStringList Mac::listMountedVolumes()
{
    // if (G::isLogger)
        G::log("Mac::listMountedVolumes");
    QStringList usbVolumes;
    struct statfs *mnts;
    int mountCount = getmntinfo(&mnts, MNT_NOWAIT);

    if (mountCount == 0) {
        return usbVolumes; // No mounted volumes
    }

    for (int i = 0; i < mountCount; i++) {
        QString devicePath = QString::fromUtf8(mnts[i].f_mntfromname);
        QString mountPoint = QString::fromUtf8(mnts[i].f_mntonname);

        // Extract BSD name from device path (e.g., "/dev/disk2s1" -> "disk2s1")
        if (devicePath.startsWith("/dev/disk")) {
            QString bsdName = devicePath.mid(5); // Remove "/dev/"

            // Check if it's a USB device
            if (isUsbDevice(bsdName)) {
                QString volumeName = mountPoint.section('/', -1); // Extract last part of path
                usbVolumes.append(volumeName + " (" + mountPoint + ")");
            }
        }
    }
    return usbVolumes;

  /*
    if (G::isLogger) G::log("Mac::listMountedVolumes");

    QStringList usbList;
    CFMutableDictionaryRef matchingDict;
    io_iterator_t iter;
    io_service_t service;

    // Match all USB devices
    matchingDict = IOServiceMatching(kIOUSBDeviceClassName);
    if (!matchingDict) {
        G::issue("Error", "IOServiceMatching failed for USB devices", "Mac::listUsbDevices");
        return usbList;
    }

    // Get iterator of matching devices
    kern_return_t kr = IOServiceGetMatchingServices(kIOMasterPortDefault, matchingDict, &iter);
    if (kr != KERN_SUCCESS) {
        G::issue("Error", "IOServiceGetMatchingServices failed", "Mac::listMountedVolumes");
        return usbList;
    }

    // Iterate through devices
    while ((service = IOIteratorNext(iter))) {
        CFStringRef cfVendor, cfProduct;
        uint16_t vendorID, productID;
        io_name_t deviceName;

        // Get vendor name
        cfVendor = (CFStringRef)IORegistryEntryCreateCFProperty(service, CFSTR(kUSBVendorString), kCFAllocatorDefault, 0);
        cfProduct = (CFStringRef)IORegistryEntryCreateCFProperty(service, CFSTR(kUSBProductString), kCFAllocatorDefault, 0);

        IORegistryEntryGetName(service, deviceName);

        // Get vendor ID and product ID
        CFNumberRef vendorIDRef = (CFNumberRef)IORegistryEntryCreateCFProperty(service, CFSTR(kUSBVendorID), kCFAllocatorDefault, 0);
        CFNumberRef productIDRef = (CFNumberRef)IORegistryEntryCreateCFProperty(service, CFSTR(kUSBProductID), kCFAllocatorDefault, 0);
        if (vendorIDRef) {
            CFNumberGetValue(vendorIDRef, kCFNumberSInt16Type, &vendorID);
            CFRelease(vendorIDRef);
        }
        if (productIDRef) {
            CFNumberGetValue(productIDRef, kCFNumberSInt16Type, &productID);
            CFRelease(productIDRef);
        }

        // Convert to QString
        QString vendor = cfVendor ? QString::fromCFString(cfVendor) : "Unknown Vendor";
        QString product = cfProduct ? QString::fromCFString(cfProduct) : "Unknown Product";
        QString name = QString(deviceName);
        QString deviceInfo = QString("%1 (%2) - VID: %3, PID: %4")
            .arg(vendor, product)
            .arg(vendorID, 4, 16, QChar('0'))
            .arg(productID, 4, 16, QChar('0'));

        usbList.append(deviceInfo);

        if (cfVendor) CFRelease(cfVendor);
        if (cfProduct) CFRelease(cfProduct);
        IOObjectRelease(service);
    }

    IOObjectRelease(iter);
    return usbList;
*/
}

/*
    DRAG COUNT BADGE. A multi-file drag on macOS is one NSDraggingItem per URL (Qt's
    QCocoaDrag::maybeDragMultipleItems), and AppKit badges the cursor with that number.
    A thumbnail drag carries each image's sidecars as URLs too when started with Shift, so
    over a target that only takes images -- the Collections panel -- the badge
    over-counts. AppKit lets the DESTINATION correct it through
    NSDraggingInfo.numberOfValidItemsForDrop, but Qt never touches it and does not
    expose the dragging info, so QNSView's draggingEntered:/draggingUpdated: are wrapped
    here. Qt delivers the QDragEnter/QDragMove event SYNCHRONOUSLY inside those calls:
    the wrapper clears the request, calls Qt, and if a widget asked for a count during
    the event (setDragBadgeCount) applies it. When no widget asks -- the drag moved on to
    another widget -- the count AppKit started with is put back, so the correction never
    leaks onto other targets. Keyed by draggingSequenceNumber so a new drag starts
    clean.
*/
namespace {
int gDragBadgeRequest = -1;     // set by the widget during the current Qt event
NSInteger gDragBadgeSaved = -1; // AppKit's own count while ours is showing
NSInteger gDragBadgeSequence = -1;
IMP gOrigDraggingEntered = nullptr;
IMP gOrigDraggingUpdated = nullptr;

void applyDragBadge(id<NSDraggingInfo> sender)
{
    if (sender.draggingSequenceNumber != gDragBadgeSequence) {
        gDragBadgeSequence = sender.draggingSequenceNumber;
        gDragBadgeSaved = -1;
    }
    if (gDragBadgeRequest > 0) {
        if (gDragBadgeSaved < 0) gDragBadgeSaved = sender.numberOfValidItemsForDrop;
        sender.numberOfValidItemsForDrop = gDragBadgeRequest;
    }
    else if (gDragBadgeSaved >= 0) {
        sender.numberOfValidItemsForDrop = gDragBadgeSaved;
        gDragBadgeSaved = -1;
    }
}

NSDragOperation badgedDraggingEntered(id self, SEL cmd, id<NSDraggingInfo> sender)
{
    gDragBadgeRequest = -1;
    using Fn = NSDragOperation (*)(id, SEL, id<NSDraggingInfo>);
    const NSDragOperation op = reinterpret_cast<Fn>(gOrigDraggingEntered)(self, cmd, sender);
    applyDragBadge(sender);
    return op;
}

NSDragOperation badgedDraggingUpdated(id self, SEL cmd, id<NSDraggingInfo> sender)
{
    gDragBadgeRequest = -1;
    using Fn = NSDragOperation (*)(id, SEL, id<NSDraggingInfo>);
    const NSDragOperation op = reinterpret_cast<Fn>(gOrigDraggingUpdated)(self, cmd, sender);
    applyDragBadge(sender);
    return op;
}
}  // namespace

void Mac::installDragBadgeHook()
{
    if (gOrigDraggingEntered) return;
    Class cls = NSClassFromString(@"QNSView");
    if (!cls) {
        qWarning() << "Mac::installDragBadgeHook: QNSView not found";
        return;
    }
    Method entered = class_getInstanceMethod(cls, @selector(draggingEntered:));
    Method updated = class_getInstanceMethod(cls, @selector(draggingUpdated:));
    if (!entered || !updated) return;
    gOrigDraggingEntered = method_setImplementation(
        entered, reinterpret_cast<IMP>(badgedDraggingEntered));
    gOrigDraggingUpdated = method_setImplementation(
        updated, reinterpret_cast<IMP>(badgedDraggingUpdated));
}

void Mac::setDragBadgeCount(int n)
{
    gDragBadgeRequest = n;
}

/*
    DRAG OPERATION MASK. AppKit asks the drag SOURCE which operations it allows, once
    for targets inside the application and once for targets outside it
    (draggingSession:sourceOperationMaskForDraggingContext:). Qt answers both with the
    QDrag's supported actions (qnsview_dragging.mm), so a thumbnail drag offering
    Copy+Move -- needed for a real move cursor and MoveAction inside Winnow -- also let
    Finder MOVE the files. The wrapper keeps Qt's answer inside the application and,
    while a thumbnail drag has asked for it (setDragOutsideCopyOnly), narrows the
    outside answer to Copy. If Qt ever renames the class or selector the hook is not
    installed, installDragMaskHook returns false, and IconView falls back to a
    Copy-only drag (Utilities/dragintent.h).
*/
namespace {
bool gDragOutsideCopyOnly = false;
IMP gOrigSourceMask = nullptr;

NSDragOperation maskedSourceOperation(id self, SEL cmd, NSDraggingSession *session,
                                      NSDraggingContext context)
{
    using Fn = NSDragOperation (*)(id, SEL, NSDraggingSession *, NSDraggingContext);
    const NSDragOperation op = reinterpret_cast<Fn>(gOrigSourceMask)(self, cmd, session,
                                                                     context);
    if (gDragOutsideCopyOnly && context == NSDraggingContextOutsideApplication)
        return op & NSDragOperationCopy;
    return op;
}
}  // namespace

bool Mac::installDragMaskHook()
{
    if (gOrigSourceMask) return true;
    static bool failed = false;
    if (failed) return false;
    Class cls = NSClassFromString(@"QNSView");
    SEL sel = @selector(draggingSession:sourceOperationMaskForDraggingContext:);
    Method m = cls ? class_getInstanceMethod(cls, sel) : nullptr;
    if (!m) {
        failed = true;
        G::issue("Warning",
                 "QNSView drag source mask not found: thumbnail drags fall back to "
                 "copy-only.", "Mac::installDragMaskHook");
        return false;
    }
    gOrigSourceMask = method_setImplementation(m, reinterpret_cast<IMP>(maskedSourceOperation));
    return true;
}

void Mac::setDragOutsideCopyOnly(bool on)
{
    gDragOutsideCopyOnly = on;
}

/*
    DRAG MOVED. The live drag status (IconView::startDrag) needs to hear about the
    pointer wherever it is. A QTimer is not dependable during a macOS drag: the Cocoa
    dispatcher skips timer callbacks while code is inside a manual processEvents
    (qcocoaeventdispatcher.mm, runLoopTimerCallback), and over a Winnow window no ticks
    arrived at all (measured 2026-11-20). AppKit instead tells the drag SOURCE of every
    move through NSDraggingSource's draggingSession:movedToPoint:, inside the
    application and out. Qt's QNSView, the source of every Qt drag, does not implement
    it, so it is added here; if a future Qt implements it, Qt's is wrapped and still
    called.
*/
namespace {
std::function<void()> gDragMoved;
IMP gOrigMovedToPoint = nullptr;
bool gMovedHookInstalled = false;

void dragMovedToPoint(id self, SEL cmd, NSDraggingSession *session, NSPoint point)
{
    if (gOrigMovedToPoint) {
        using Fn = void (*)(id, SEL, NSDraggingSession *, NSPoint);
        reinterpret_cast<Fn>(gOrigMovedToPoint)(self, cmd, session, point);
    }
    if (gDragMoved) gDragMoved();
}
}  // namespace

bool Mac::setDragMovedHandler(std::function<void()> onMoved)
{
    gDragMoved = std::move(onMoved);
    if (gMovedHookInstalled) return true;
    static bool failed = false;
    if (failed) return false;
    Class cls = NSClassFromString(@"QNSView");
    SEL sel = @selector(draggingSession:movedToPoint:);
    if (!cls) {
        failed = true;
        G::issue("Warning", "QNSView not found: the drag status cannot follow the pointer.",
                 "Mac::setDragMovedHandler");
        return false;
    }
    if (Method m = class_getInstanceMethod(cls, sel)) {
        gOrigMovedToPoint = method_setImplementation(m, reinterpret_cast<IMP>(dragMovedToPoint));
    }
    else {
        // void return, id self, SEL, NSDraggingSession *, NSPoint
        if (!class_addMethod(cls, sel, reinterpret_cast<IMP>(dragMovedToPoint),
                             "v@:@{CGPoint=dd}")) {
            failed = true;
            return false;
        }
    }
    gMovedHookInstalled = true;
    return true;
}

static NSPasteboard *PasteboardNamed(const QString &board)
{
    return board.isEmpty() ? [NSPasteboard generalPasteboard]
                           : [NSPasteboard pasteboardWithName:board.toNSString()];
}

/*
    The picture on the pasteboard (Utilities/clipboardimage.h). PNG first, being straight
    alpha as stored; Photoshop offers only TIFF. ImageIO decodes either; it is drawn into
    a bitmap in the picture's OWN color space, so no value is converted on the way, and
    the premultiplied result is divided out once by Qt. A picture that is not RGB (gray,
    CMYK, Lab) is drawn into sRGB instead.
*/
QImage Mac::clipboardImage(const QString &board)
{
    QImage image;
    @autoreleasepool {
        NSPasteboard *pb = PasteboardNamed(board);
        NSData *data = [pb dataForType:NSPasteboardTypePNG];
        if (!data) data = [pb dataForType:NSPasteboardTypeTIFF];
        if (!data) return image;
        CGImageSourceRef source = CGImageSourceCreateWithData((CFDataRef)data, NULL);
        if (!source) return image;
        CGImageRef cg = CGImageSourceCreateImageAtIndex(source, 0, NULL);
        CFRelease(source);
        if (!cg) return image;

        const size_t w = CGImageGetWidth(cg), h = CGImageGetHeight(cg);
        const bool deep = CGImageGetBitsPerComponent(cg) > 8;
        CGColorSpaceRef own = CGImageGetColorSpace(cg);         // not owned
        const bool rgb = own && CGColorSpaceGetModel(own) == kCGColorSpaceModelRGB
                         && CGColorSpaceSupportsOutput(own);
        CGColorSpaceRef space = rgb ? CGColorSpaceRetain(own)
                                    : CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
        QImage out(int(w), int(h), deep ? QImage::Format_RGBA64_Premultiplied
                                        : QImage::Format_RGBA8888_Premultiplied);
        if (!out.isNull()) {
            out.fill(Qt::transparent);
            const uint32_t info = uint32_t(kCGImageAlphaPremultipliedLast) |
                (deep ? uint32_t(kCGBitmapByteOrder16Little)
                      : uint32_t(kCGBitmapByteOrder32Big));
            CGContextRef ctx = CGBitmapContextCreate(out.bits(), w, h, deep ? 16 : 8,
                                                     size_t(out.bytesPerLine()), space,
                                                     info);
            if (ctx) {
                CGContextSetBlendMode(ctx, kCGBlendModeCopy);
                CGContextDrawImage(ctx, CGRectMake(0, 0, w, h), cg);
                CGContextRelease(ctx);
                image = out.convertToFormat(deep ? QImage::Format_RGBA64
                                                 : QImage::Format_RGBA8888);
                QColorSpace cs(QColorSpace::SRgb);
                if (rgb) {
                    if (CFDataRef icc = CGColorSpaceCopyICCData(space)) {
                        const QColorSpace tagged = QColorSpace::fromIccProfile(
                            QByteArray(reinterpret_cast<const char *>(CFDataGetBytePtr(icc)),
                                       qsizetype(CFDataGetLength(icc))));
                        if (tagged.isValid()) cs = tagged;
                        CFRelease(icc);
                    }
                }
                image.setColorSpace(cs);
            }
        }
        CGColorSpaceRelease(space);
        CGImageRelease(cg);
    }
    return image;
}

QByteArray Mac::clipboardData(const QString &type, const QString &board)
{
    @autoreleasepool {
        NSData *data = [PasteboardNamed(board) dataForType:type.toNSString()];
        return data ? QByteArray::fromNSData(data) : QByteArray();
    }
}

bool Mac::setClipboardImage(const QByteArray &png, const QByteArray &tiff,
                            const QString &noteType, const QByteArray &note,
                            const QString &board)
{
/*
    Both, already encoded, in the order an application should prefer them, and a note of
    Winnow's own about them, if any. The bytes are copied by the pasteboard, so they stay
    there after Winnow quits.
*/
    bool ok = false;
    @autoreleasepool {
        NSPasteboard *pb = PasteboardNamed(board);
        [pb clearContents];
        if (!png.isEmpty())
            ok = [pb setData:png.toNSData() forType:NSPasteboardTypePNG];
        if (!tiff.isEmpty())
            ok = [pb setData:tiff.toNSData() forType:NSPasteboardTypeTIFF] || ok;
        if (ok && !note.isEmpty())
            [pb setData:note.toNSData() forType:noteType.toNSString()];
    }
    return ok;
}

void Mac::discardClipboard(const QString &board)
{
    if (board.isEmpty()) return;                    // never the user's
    @autoreleasepool { [PasteboardNamed(board) releaseGlobally]; }
}
