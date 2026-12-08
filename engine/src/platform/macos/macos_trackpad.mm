#ifdef HN_PLATFORM_MACOS
#import <Cocoa/Cocoa.h>
#import <IOKit/IOKitLib.h>
#include <dlfcn.h>
#include <algorithm>
#include <deque>
#include "macos_trackpad.h"

// Manual retain/release, like macos_file_dialog_bridge.mm (the engine isn't built with ARC).
namespace Honey::MacOSTrackpad {
    static id s_monitor = nil;
    static Callback s_on_deep_click;

    // A deep click is a quick rise in pressure, not a level: holding a level steady while dragging is hard, a push
    // is easy. Starts disarmed and arms once pressure has fallen k_rearm_drop below its peak, which skips the click
    // that started the press and the jump when the pressure mode switches. Armed, it fires when pressure is k_rise
    // above its minimum over the last k_window seconds, then disarms. Values from the A1.7 logging spike
    // (0.2/0.1 s and 0.3/0.2 s worked as well).
    class DeepClickDetector {
    public:
        bool feed(float pressure, double time) {   // true = a deep click
            m_samples.emplace_back(time, pressure);
            while (m_samples.front().first < time - k_window)
                m_samples.pop_front();

            if (!m_armed) {
                m_peak = std::max(m_peak, pressure);
                m_armed = pressure <= m_peak - k_rearm_drop;
                return false;
            }
            float lowest = pressure;
            for (const auto& [t, p] : m_samples)
                lowest = std::min(lowest, p);
            if (pressure - lowest < k_rise)
                return false;
            m_armed = false;
            m_peak = pressure;
            return true;
        }

        void reset() {
            m_samples.clear();
            m_peak = 0.0f;
            m_armed = false;
        }

    private:
        static constexpr float k_rise = 0.25f;
        static constexpr double k_window = 0.15;
        static constexpr float k_rearm_drop = 0.1f;

        std::deque<std::pair<double, float>> m_samples;   // (NSEvent timestamp, pressure), the last k_window seconds
        float m_peak = 0.0f;                              // highest pressure since disarming
        bool m_armed = false;
    };

    static DeepClickDetector s_detector;
    static bool s_deep_clicked = false;   // since the last new_frame
    static bool s_generic_set = false;   // this press has been switched to the generic pressure behaviour

    static void on_event(NSEvent* e) {
        switch (e.type) {
            case NSEventTypeLeftMouseDown:
                s_generic_set = false;
                s_detector.reset();
                break;
            case NSEventTypeLeftMouseDragged:
                // The default behaviour has no deep click once a drag starts, so switching every drag costs nothing.
                // Generic is a plain 0..1 signal; the default one is smoothed until pushes blur. Takes effect within a
                // frame (A1.7 spike); AppKit puts the default back on mouse up.
                if (!s_generic_set) {
                    s_generic_set = true;
                    NSPressureConfiguration* config =
                        [[NSPressureConfiguration alloc] initWithPressureBehavior:NSPressureBehaviorPrimaryGeneric];
                    [config set];
                    [config release];
                }
                break;
            case NSEventTypePressure:
                // Only samples already in the generic behaviour: switching makes the value jump.
                if (e.pressureBehavior != NSPressureBehaviorPrimaryGeneric)
                    s_detector.reset();
                else if (s_detector.feed((float)e.pressure, e.timestamp)) {
                    s_deep_clicked = true;
                    if (s_on_deep_click)
                        s_on_deep_click();
                }
                break;
            default:
                break;
        }
    }

    // The public haptic patterns are all much weaker than the trackpad's own deep click. The private
    // MultitouchSupport framework can play that click on demand: it's undocumented, so everything is looked up at
    // runtime, and if any step fails haptic_tick falls back to the public pattern. Accepted as fragile (A1.7).
    namespace Actuator {
        using CreateFn = CFTypeRef (*)(UInt64 device_id);
        using OpenFn = IOReturn (*)(CFTypeRef actuator);
        using CloseFn = IOReturn (*)(CFTypeRef actuator);
        using ActuateFn = IOReturn (*)(CFTypeRef actuator, SInt32 actuation_id, UInt32 unknown1, Float32 unknown2,
                                       Float32 unknown3);

        static constexpr SInt32 k_strong_click = 6;   // the strongest of the known actuation IDs

        static bool s_tried = false;
        static CFTypeRef s_actuator = nullptr;
        static CloseFn s_close = nullptr;
        static ActuateFn s_actuate = nullptr;

        // Opens the first multitouch device with an actuator (the built-in trackpad, or a Magic Trackpad). Once.
        static void open() {
            if (s_tried) return;
            s_tried = true;

            void* lib = dlopen("/System/Library/PrivateFrameworks/MultitouchSupport.framework/MultitouchSupport",
                               RTLD_LAZY);
            if (!lib) return;
            auto create = (CreateFn)dlsym(lib, "MTActuatorCreateFromDeviceID");
            auto open_fn = (OpenFn)dlsym(lib, "MTActuatorOpen");
            s_close = (CloseFn)dlsym(lib, "MTActuatorClose");
            s_actuate = (ActuateFn)dlsym(lib, "MTActuatorActuate");
            if (!create || !open_fn || !s_close || !s_actuate) return;

            io_iterator_t it = IO_OBJECT_NULL;
            if (IOServiceGetMatchingServices(kIOMainPortDefault, IOServiceMatching("AppleMultitouchDevice"), &it) !=
                KERN_SUCCESS)
                return;
            for (io_object_t device; !s_actuator && (device = IOIteratorNext(it)) != IO_OBJECT_NULL;) {
                CFTypeRef id_ref = IORegistryEntryCreateCFProperty(device, CFSTR("Multitouch ID"), kCFAllocatorDefault, 0);
                UInt64 device_id = 0;
                if (id_ref && CFGetTypeID(id_ref) == CFNumberGetTypeID() &&
                    CFNumberGetValue((CFNumberRef)id_ref, kCFNumberSInt64Type, &device_id)) {
                    CFTypeRef actuator = create(device_id);
                    if (actuator && open_fn(actuator) == kIOReturnSuccess)
                        s_actuator = actuator;
                    else if (actuator)
                        CFRelease(actuator);
                }
                if (id_ref) CFRelease(id_ref);
                IOObjectRelease(device);
            }
            IOObjectRelease(it);
        }

        static void close() {
            if (s_actuator) {
                s_close(s_actuator);
                CFRelease(s_actuator);
                s_actuator = nullptr;
            }
            s_tried = false;
        }

        static bool click() {
            open();
            return s_actuator && s_actuate(s_actuator, k_strong_click, 0, 0.0f, 2.0f) == kIOReturnSuccess;
        }
    }

    void install(Callback on_deep_click) {
        if (s_monitor) return;
        s_on_deep_click = std::move(on_deep_click);
        const NSEventMask mask = NSEventMaskLeftMouseDown | NSEventMaskLeftMouseDragged | NSEventMaskPressure;
        @autoreleasepool {
            s_monitor = [NSEvent addLocalMonitorForEventsMatchingMask:mask handler:^NSEvent*(NSEvent* e) {
                on_event(e);
                return e;
            }];
            [s_monitor retain];
        }
    }

    void remove() {
        if (s_monitor) {
            [NSEvent removeMonitor:s_monitor];
            [s_monitor release];
            s_monitor = nil;
        }
        s_on_deep_click = nullptr;
        s_detector.reset();
        Actuator::close();
    }

    void new_frame() {
        s_deep_clicked = false;
    }

    bool deep_clicked() {
        return s_deep_clicked;
    }

    void haptic_tick() {
        if (Actuator::click())
            return;
        [[NSHapticFeedbackManager defaultPerformer] performFeedbackPattern:NSHapticFeedbackPatternLevelChange
                                                           performanceTime:NSHapticFeedbackPerformanceTimeNow];
    }
}
#endif
