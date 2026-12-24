A Mac app that boots a small test under Apple's Virtualization framework and shows what reaches the host. It tests three versions of edk2's VirtioSerialDxe driver, one after the other:

- the main fix alone (branch `virtio-serial-queues-before-driver-ok`, a65e0e564)
- all four changes together (branch `virtio-serial-all-changes`, 282ead28c)
- the unfixed driver that edk2 has today (b37246cc4)

It runs on macOS 13 and later, on Apple silicon and Intel. It needs no installation and no network, and takes about two minutes. It writes only to a temporary folder, and deletes that after each test.

1. Open `VirtioSerialTest.dmg` and drag the app to Applications, over the old one if you still have it.
2. Open the app. It isn't notarized, so macOS stops it the first time. Go to System Settings > Privacy & Security, choose Open Anyway, and open it again.
3. When it says Done, press Copy report.

The report should show PASS four times, for the main fix and the four changes, and EXPECTED FAIL twice, for the unfixed driver. Its last line sums it up.
