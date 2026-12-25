# AMD PCnet Ethernet support

A user's real VirtualBox NAT VM used the **Am79C973** NIC type (AMD
PCnet-FAST III), whereas the kernel previously initialized only RTL8139
and Intel 82540EM. The old guest therefore had no supported Ethernet
adapter and its socket connect calls returned ENETDOWN (100).

The independent BasicOS kernel now discovers PCI 1022:2000, enables the
legacy I/O BAR and bus master, resets/stops the controller, selects AMD
software style 2 (32-bit DMA), validates the initialized MAC and low DMA
regions, and starts a 64-entry receive and 8-entry transmit ring in
polled mode. Ethernet frames stay within the standard MTU; the driver
pads short transmit frames and discards received FCS, errors, truncated
or chained descriptors while returning every consumed descriptor. No
Linux host driver, fake DHCP address, or weakened network policy is used.
The existing RTL8139 and E1000 paths retain their selection priority.

Reference: [AMD Am79C973/975 datasheet 21510](https://www.amd.com/content/dam/amd/en/documents/archived-tech-docs/datasheets/21510.pdf)
(initialization block and style-2 descriptors); [QEMU 10.0 PCnet device](https://github.com/qemu/qemu/blob/v10.0.0/hw/net/pcnet.c)
for emulator interoperability. These are interface references; the
driver is a BasicOS-native implementation.

## Verification

`make verify-native` includes a host PCI/I/O substitute that executes
the real driver code: initialization failure cleanup, 192 RX descriptors
over three rings, invalid/short/oversize/chained frame rearming, TX ring
wrap and Ethernet minimum-frame padding. Complete 32- and 64-bit kernel
builds and host suite passed.

Actual QEMU 10.0.13 guests (1 GiB x86-64, same disk and kernel, NAT, actual
`pcnet`, `e1000`, and `rtl8139` device models) booted BasicOS
and acquired **10.0.2.15 by DHCP**. The dynamically linked Linux-ABI
`tests/pcnet-network-guest.c` ran against a disposable host loopback
TCP/UDP echo server reached through the guest NAT gateway 10.0.2.2.
Each run sent and received 128 UDP datagrams (131,072 bytes) and 64
4 KiB TCP records (262,144 bytes), verified every byte, and exited zero.
The host counted exactly the same datagrams and bytes; socket and IPv4
endpoint storage returned to zero. All three PCnet runs and one run
for each existing adapter passed. The QEMU PCnet model is the Am79C970A
variant of the register-compatible family. The exact VirtualBox
Am79C973 model and physical hardware were not yet tested; neither was
a real Chrome website or YouTube playback in this test.


## Actual VirtualBox FAST III and external HTTPS (December 25)

The exact Am79C973 VirtualBox NAT model was then tested on the owner's Windows
computer in a separate disposable 384 MiB, single-vCPU guest. The existing
LXQt test VM remained running, with its original configuration unchanged.
A test-only boot image linked the same PCnet driver and V150 kernel objects
and automatically ran the actual signed Debian curl 8.14.1 (8.14.1-2+deb13u7)
and OpenSSL 3.5.9 from an isolated exFAT disk. The version probe exited zero.
Both requests used the signed Debian CA bundle with explicit `--cacert`;
neither disabled certificate verification nor used a host proxy. The serial
log verified real DHCP `10.0.2.15`, DNS, TCP 443 and the following actual HTTPS
responses:

| URL | HTTP status | Downloaded bytes | Exit |
|---|---:|---:|---:|
| https://www.google.com/ | 200 | 90,652 | 0 |
| https://example.com/ | 200 | 577 | 0 |

All socket and IPv4 endpoint allocations returned to zero. The probe finished
successfully and only the disposable network-test VM was powered off;
its disk, ISO and serial evidence were retained. This verifies actual
VirtualBox PCnet-FAST III external network functionality with real curl.
It is not proof of Chrome UI, Google search, YouTube playback, or physical
PCnet hardware. The graphical LXQt/Chrome test remains a separate step.
