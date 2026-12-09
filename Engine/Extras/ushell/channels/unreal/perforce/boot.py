# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import os
import p4utils
import flow.cmd

#-------------------------------------------------------------------------------
class Boot(flow.cmd.Cmd):
    def run(self, env):
        self.print_info("Perforce environment")

        ignore = env.get("P4IGNORE", "")
        ignore = ignore.split(";") if ignore else []
        if ".p4ignore.txt" not in ignore:
            ignore.append(".p4ignore.txt")
        ignore = ";".join(ignore)

        env["P4IGNORE"] = ignore
        env["P4CONFIG"] = p4utils.get_p4config_name()
        if editor := p4utils.get_p4_set("P4EDITOR"):
            env["P4EDITOR"] = editor

        print("P4CONFIG = " + env["P4CONFIG"])
        print("P4IGNORE = " + env["P4IGNORE"])
        print()

        return super().run(env)
