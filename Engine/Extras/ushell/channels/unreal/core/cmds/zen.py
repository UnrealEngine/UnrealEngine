# Copyright Epic Games, Inc. All Rights Reserved.

import os
import sys
import shutil
import unreal
import unrealcmd
import unreal.cmdline
import unreal.zencmd
import http.client
import json
import hashlib

#-------------------------------------------------------------------------------
class Dashboard(unreal.zencmd.ZenUETargetBaseCmd):
    """ Starts the zen dashboard GUI."""

    def main(self):
        return self.run_ue_program_target("ZenDashboard")

#-------------------------------------------------------------------------------
class Start(unreal.zencmd.ZenUETargetBaseCmd):
    """ Starts an instance of zenserver."""
    SponsorProcessID = unrealcmd.Opt("", "Process ID to be added as a sponsor process for the zenserver process")

    def main(self):
        args = []
        if self.args.SponsorProcessID:
            args.append("-SponsorProcessID=" + str(self.args.SponsorProcessID))
        elif sys.platform != 'win32':
            grandparent_pid = os.popen("ps -p %d -oppid=" % os.getppid()).read().strip()
            args.append("-SponsorProcessID=" + grandparent_pid)
        else:
            args.append("-SponsorProcessID=" + str(os.getppid()))

        return self.run_ue_program_target("ZenLaunch", args)

#-------------------------------------------------------------------------------
class Stop(unreal.zencmd.ZenUtilityBaseCmd):
    """ Stops any running instance of zenserver."""

    def main(self):
        return self.run_zen_utility(["down"])

#-------------------------------------------------------------------------------
class Status(unreal.zencmd.ZenUtilityBaseCmd):
    """ Get the status of running zenserver instances."""

    def main(self):
        return self.run_zen_utility(["status"])

#-------------------------------------------------------------------------------
class Version(unreal.zencmd.ZenUtilityBaseCmd):
    """ Get the version of the in-tree zenserver executable."""

    def main(self):
        return self.run_zen_utility(["version"])

#-------------------------------------------------------------------------------
class ImportSnapshot(unreal.zencmd.ZenUtilityBaseCmd):
    """ Imports an oplog snapshot into the running zenserver process."""
    snapshotdescriptor = unrealcmd.Arg(str, "Snapshot descriptor file path to import from")
    snapshotindex = unrealcmd.Arg(0, "0-based index of the snapshot within the snapshot descriptor to import from")
    projectid = unrealcmd.Opt("", "The zen project ID to import into (defaults to an ID based on the current ushell project)")
    oplog = unrealcmd.Opt("", "The zen oplog to import into (defaults to the oplog name in the snapshot)")
    sourcehost = unrealcmd.Opt("", "The source host to import from (defaults to the host specified in the snapshot)")
    asyncimport = unrealcmd.Opt(False, "Trigger import but don't wait for completion")
    forceimport = unrealcmd.Opt(False, "Force import of all attachments")

    def complete_projectid(self, prefix):
        return self.perform_project_completion(prefix)

    def complete_oplog(self, prefix):
        return self.perform_oplog_completion(prefix, self.get_project_or_default(self.args.projectid))

    def complete_snapshotdescriptor(self, prefix):
        prefix = prefix or "."
        for item in os.scandir(prefix):
            if item.name.endswith(".json"):
                yield item.name
                return

        for item in os.scandir(prefix):
            if item.is_dir():
                yield item.name + "/"

    @unrealcmd.Cmd.summarise
    def main(self):
        self.launch_zenserver_if_not_running()
        try:
            with open(self.args.snapshotdescriptor, "rt") as file:
                descriptor = json.load(file)
        except FileNotFoundError:
            self.print_error(f"Error accessing snapshot descriptor file {self.args.snapshotdescriptor}")
            return False

        snapshot = descriptor["snapshots"][self.args.snapshotindex]

        return self.import_snapshot(snapshot, self.args.sourcehost, self.args.projectid, self.args.oplogid, self.args.asyncimport, self.args.forceimport)
