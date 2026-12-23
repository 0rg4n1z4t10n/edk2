A Mac app that boots a small test under Apple's Virtualization.framework, with the stock VirtioSerialDxe driver of edk2 and with the patched one of the branch `virtio-serial-queues-before-driver-ok`, and shows what reaches the host.

It runs on macOS 13 and later, on Apple silicon and Intel. It needs no installation and no network, and takes about a minute.

1. Open `VirtioSerialTest.dmg` and drag the app to Applications.
2. Open the app. It isn't notarized, so macOS stops it the first time. Go to System Settings > Privacy & Security, choose Open Anyway, and open it again.
3. When it says Done, press Copy report.

The patched driver should pass twice. The stock driver is expected to fail.
