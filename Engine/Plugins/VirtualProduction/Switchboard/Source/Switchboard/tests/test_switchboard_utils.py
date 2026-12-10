# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

from ipaddress import ip_address
import unittest

from switchboard import switchboard_utils as sb_utils


# To run these tests:
# > cd ...\Engine\Plugins\VirtualProduction\Switchboard\Source\Switchboard
# > ..\..\..\..\..\Extras\ThirdPartyNotUE\SwitchboardThirdParty\Python\Scripts\activate
# (switchboard_venv) > python -m unittest discover -v -s tests\


class ParseIpAddressTestCase(unittest.TestCase):
    def test_valid_addresses(self):
        self.assertEqual(
            sb_utils.parse_ip_address("192.168.74.179"), ip_address("192.168.74.179")
        )
        self.assertEqual(
            sb_utils.parse_ip_address("127.0.0.1"), ip_address("127.0.0.1")
        )
        self.assertEqual(sb_utils.parse_ip_address("::1"), ip_address("::1"))

    def test_invalid_addresses(self):
        # Two addresses run together, as when a new address is typed without clearing the old one
        self.assertIsNone(sb_utils.parse_ip_address("10.69.20.106192.168.74.179"))
        # Partly typed
        self.assertIsNone(sb_utils.parse_ip_address("192.168."))
        self.assertIsNone(sb_utils.parse_ip_address("not an address"))

    def test_empty_and_missing_addresses(self):
        self.assertIsNone(sb_utils.parse_ip_address(""))
        self.assertIsNone(sb_utils.parse_ip_address(None))

    def test_equal_addresses_match(self):
        self.assertEqual(
            sb_utils.parse_ip_address("192.168.74.179"),
            sb_utils.parse_ip_address("192.168.74.179"),
        )


class HostKeyTestCase(unittest.TestCase):
    def test_ip_addresses(self):
        self.assertEqual(sb_utils.host_key("192.168.74.179"), ip_address("192.168.74.179"))
        self.assertNotEqual(sb_utils.host_key("192.168.74.179"), sb_utils.host_key("10.69.20.106"))

    def test_host_names(self):
        self.assertEqual(sb_utils.host_key("Render-PC-01"), sb_utils.host_key(" render-pc-01 "))
        self.assertNotEqual(sb_utils.host_key("render-pc-01"), sb_utils.host_key("render-pc-02"))

    def test_invalid_addresses_dont_raise(self):
        # Two addresses run together compare as an (unreachable) host name instead of raising
        self.assertEqual(
            sb_utils.host_key("10.69.20.106192.168.74.179"), "10.69.20.106192.168.74.179"
        )
        self.assertEqual(sb_utils.host_key("192.168."), "192.168.")

    def test_empty_and_missing_addresses(self):
        self.assertIsNone(sb_utils.host_key(""))
        self.assertIsNone(sb_utils.host_key("   "))
        self.assertIsNone(sb_utils.host_key(None))
        self.assertNotEqual(
            sb_utils.parse_ip_address("192.168.74.179"),
            sb_utils.parse_ip_address("10.69.20.106"),
        )
        # An invalid address never matches a valid one
        self.assertNotEqual(
            sb_utils.parse_ip_address("192.168.74.17x"),
            sb_utils.parse_ip_address("192.168.74.179"),
        )


if __name__ == "__main__":
    unittest.main()
