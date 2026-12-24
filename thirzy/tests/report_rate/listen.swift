// Counts the mouse reports that ./build.sh rate firmware sends, and shows when
// they arrive. Ignores everything else the keyboard sends.
//
//   swiftc -O listen.swift -o /tmp/listen && /tmp/listen [sweeps]

import Foundation
import IOKit.hid

let rates = [100, 200, 400, 700, 1000]  // the same in src/report_rate_test.c
let mouseReport: UInt32 = 3
let sweeps = CommandLine.arguments.count > 1 ? Int(CommandLine.arguments[1])! : 3

setvbuf(stdout, nil, _IOLBF, 0)
var timebase = mach_timebase_info_data_t()
mach_timebase_info(&timebase)
func ms(_ ticks: UInt64) -> Double {
    Double(ticks) * Double(timebase.numer) / Double(timebase.denom) / 1e6
}

var times: [Double] = []
var step = -1  // -1: waiting for the long pause before a sweep
var sweep = 0
var last = ms(mach_absolute_time())

func median(_ values: [Double]) -> Double {
    values.isEmpty ? 0 : values.sorted()[values.count / 2]
}

func finishStep() {
    defer { times = [] }
    guard step >= 0, step < rates.count, times.count > 10 else { return }
    let gaps = zip(times.dropFirst(), times).map { $0 - $1 }
    // Reports under 1 ms apart came together
    let betweenGroups = gaps.filter { $0 >= 1 }
    let perSecond = Double(gaps.count) / (times.last! - times.first!) * 1000
    print(String(format: "%6d sent/s: %6.0f arrived/s, %5d in total, a group every %5.2f ms, %4.1f per group, longest gap %5.1f ms",
                 rates[step], perSecond, times.count, median(betweenGroups),
                 Double(times.count) / Double(betweenGroups.count + 1), gaps.max()!))
}

guard IOHIDRequestAccess(kIOHIDRequestTypeListenEvent) else {
    print("Allow this terminal in System Settings > Privacy & Security > Input Monitoring, restart it, and run this again")
    exit(1)
}

let manager = IOHIDManagerCreate(kCFAllocatorDefault, IOOptionBits(kIOHIDOptionsTypeNone))
IOHIDManagerSetDeviceMatching(manager, [kIOHIDVendorIDKey: 0x1D50, kIOHIDProductIDKey: 0x615E,
                                        kIOHIDTransportKey: "Bluetooth Low Energy"] as CFDictionary)
IOHIDManagerRegisterDeviceMatchingCallback(manager, { _, _, _, device in
    print("Listening to", IOHIDDeviceGetProperty(device, kIOHIDProductKey as CFString) ?? "a keyboard")
}, nil)
IOHIDManagerRegisterInputReportWithTimeStampCallback(manager, { _, _, _, _, id, _, _, timestamp in
    guard id == mouseReport else { return }
    let now = ms(timestamp)
    if now - last > 5000 { step = 0 }
    times.append(now)
    last = now
}, nil)
IOHIDManagerScheduleWithRunLoop(manager, CFRunLoopGetMain(), CFRunLoopMode.defaultMode.rawValue)
let opened = IOHIDManagerOpen(manager, IOOptionBits(kIOHIDOptionsTypeNone))
guard opened == kIOReturnSuccess else {
    print(String(format: "Can't listen to the keyboard: %08x", opened))
    exit(1)
}

// A step is over when nothing came for half a second
Timer.scheduledTimer(withTimeInterval: 0.1, repeats: true) { _ in
    guard !times.isEmpty, ms(mach_absolute_time()) - last > 500 else { return }
    finishStep()
    guard step >= 0 else { return }
    step += 1
    if step == rates.count {
        sweep += 1
        step = -1
        print("")
        if sweep == sweeps { exit(0) }
    }
}
print("Waiting for the next sweep. Leave the keyboard alone meanwhile.")
CFRunLoopRun()
