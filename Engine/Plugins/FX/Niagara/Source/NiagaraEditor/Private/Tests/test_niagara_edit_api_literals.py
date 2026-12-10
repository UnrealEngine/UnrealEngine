# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

"""Run with UnrealEditor-Cmd -run=pythonscript -script=<this file>."""

import gc
import sys
import unittest

import unreal


class LiteralApiTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.literals = unreal.get_editor_subsystem(unreal.NiagaraEditApiSubsystem).literals

    def test_value_conversions_and_exceptions(self):
        values = self.literals
        self.assertTrue(values.get_bool(values.make_bool(True)))
        self.assertFalse(values.get_bool(values.make_bool(False)))
        self.assertEqual(values.get_int(values.make_int(-17)), -17)
        self.assertEqual(values.get_float(values.make_float(1.25)), 1.25)
        vector = unreal.Vector(1.25, -2.5, 3.75)
        self.assertEqual(values.get_vector(values.make_vector(vector)), vector)
        position = unreal.Vector(1000000000.125, -2000000000.25, 3000000000.5)
        self.assertEqual(values.get_position(values.make_position(position)), position)
        with self.assertRaises(Exception):
            values.get_vector(values.make_position(position))
        with self.assertRaises(Exception):
            values.get_float(values.make_int(1))
        with self.assertRaises(Exception):
            values.make_data_interface(None)

    def test_reference_retention_and_hidden_storage(self):
        self.assertIn("niagara", unreal.NiagaraLiteral.__doc__.lower())
        source = unreal.new_object(unreal.load_class(None, "/Script/Niagara.NiagaraDataInterfaceVectorField"))
        value = self.literals.make_data_interface(source)
        self.assertEqual(self.literals.get_data_interface(value), source)
        with self.assertRaises(Exception):
            value.get_editor_property("value")
        with self.assertRaises(Exception):
            self.literals.make_object(value.type, source)
        with self.assertRaises(Exception):
            self.literals.get_object(value)
        del source
        gc.collect()
        unreal.collect_garbage()
        self.assertIsNotNone(self.literals.get_data_interface(value))


if __name__ == "__main__":
    result = unittest.TextTestRunner(stream=sys.stdout, verbosity=2).run(
        unittest.defaultTestLoader.loadTestsFromTestCase(LiteralApiTest)
    )
    if not result.wasSuccessful():
        raise RuntimeError("Niagara literal API smoke tests failed")
    unreal.log("NIAGARA_LITERAL_API_SMOKE_PASSED")
