#!/usr/bin/env python3
"""Offline checks for the package/driver configuration shipped in the Orux desktop."""
import importlib.machinery
import importlib.util
import json
import pathlib
import tempfile
import unittest
import xml.etree.ElementTree as ET

ROOT = pathlib.Path(__file__).resolve().parents[1]
driver_file = ROOT / "desktop/rootfs/usr/local/bin/orux-drivers"
loader = importlib.machinery.SourceFileLoader("drivers", str(driver_file))
spec = importlib.util.spec_from_loader(loader.name, loader)
drivers = importlib.util.module_from_spec(spec)
loader.exec_module(drivers)

class Desktop(unittest.TestCase):
    def test_manifest(self):
        packages = [line.strip() for line in (ROOT/"desktop/packages.list").read_text().splitlines()
                    if line.strip() and not line.startswith("#")]
        self.assertEqual(len(packages), len(set(packages)))
        self.assertTrue(set("linux-image-amd64 chromium chromium-sandbox lxqt-core labwc qt6-wayland xwayland rustc cargo nodejs wine64 libgtk-4-1 libcurl4t64 libasound2t64 libvulkan1".split()) <= set(packages))
        self.assertNotIn("libcurl3-nss", packages)
        for filename in ("rc.xml", "menu.xml"):
            ET.parse(ROOT / "desktop/rootfs/etc/xdg/labwc" / filename)

    def test_inventory(self):
        with tempfile.TemporaryDirectory() as td:
            sys = pathlib.Path(td)
            pci = sys/"bus/pci/devices/0000:00:03.0"
            pci.mkdir(parents=True)
            for k, v in dict(vendor="0x8086", device="0x100e", subsystem_vendor="0x1af4", subsystem_device="0x1100", modalias="pci:sample").items():
                (pci/k).write_text(v)
            usb = sys/"bus/usb/devices/1-1"
            usb.mkdir(parents=True)
            (usb/"idVendor").write_text("1234")
            (usb/"idProduct").write_text("5678")
            iface = usb.parent/"1-1:1.0"
            iface.mkdir()
            (iface/"bInterfaceNumber").write_text("00")
            (iface/"modalias").write_text("usb:sample")
            driver = sys/"drivers/usbhid"
            driver.mkdir(parents=True)
            (iface/"driver").symlink_to(driver)
            records = drivers.inventory(sys, lambda alias: ["test-driver"] if alias=="pci:sample" else [])
            self.assertEqual(len(records), 2)
            self.assertEqual(records[0]["windows_hardware_id"], "PCI\\VEN_8086&DEV_100E&SUBSYS_11001AF4")
            self.assertEqual(records[0]["linux_candidates"], ["test-driver"])
            self.assertEqual(records[0]["status"], "unbound")
            self.assertEqual(records[1]["windows_hardware_id"], "USB\\VID_1234&PID_5678&MI_00")
            self.assertEqual(records[1]["driver"], "usbhid")
            self.assertEqual(records[1]["linux_candidates"], [])
            json.dumps(records)

if __name__ == "__main__":
    unittest.main()
