# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import os
import tempfile
import unrealcmd
import subprocess as sp
from pathlib import Path

class Ai(unrealcmd.Cmd):
    """
    Launches an AI coding agent configured for ushell. Provides context
    about building Unreal Engine files/modules, optimized file search
    patterns using ripgrep, and modest source control.
    """
    workdir  = unrealcmd.Arg("", "Working directory to use (derived if not given)")
    toolargs = unrealcmd.Arg([str], "Pass-through arguments")
    danger   = unrealcmd.Opt(False, "Skip all the safety bits and pieces")
    resume   = unrealcmd.Opt(False, "My intent is to resume an previous session")

    def _add_tools(self, prompt_file):
        print("Tools")

        tools_path = Path(__file__).parent / "tools.md"
        tools_content = tools_path.read_text()

        # Search up the tree for code.rgignore and dirs.rgignore
        rg_cmd = "rg"
        for parent in Path(__file__).parents:
            code_ignore = parent / "code.rgignore"
            if code_ignore.exists():
                rg_cmd += f" --ignore-file=\"{code_ignore}\""
                dirs_ignore = parent / "dirs.rgignore"
                if dirs_ignore.exists():
                    rg_cmd += f" --ignore-file=\"{dirs_ignore}\""
                break

        rg_cmd = rg_cmd.replace("\\", "/")
        tools_content = tools_content.replace("{{RG}}", rg_cmd)

        prompt_file.write(tools_content)
        prompt_file.write("\n")

    def _add_ue_build(self, prompt_file):
        print("Build")

        build_path = Path(__file__).parent / "build.md"
        build_content = build_path.read_text()
        prompt_file.write(build_content)
        prompt_file.write("\n")

    def _add_ue_context(self, prompt_file, ue_context):
        lines = []

        if project := ue_context.get_project():
            lines.append(f"- Project: {project.get_name()}")

        if branch := ue_context.get_branch():
            lines.append(f"- Branch: {branch.get_name()}")

        engine_info = ue_context.get_engine().get_info()
        if (cl := engine_info.get("Changelist", 0)) > 0:
            lines.append(f"- Changelist: {cl}")

        if lines:
            print("Project/branch")
            prompt_file.write("## Unreal Engine Context\n")
            prompt_file.write("\n".join(lines))
            prompt_file.write("\n\n")

    def _add_ue(self, prompt_file):
        try:
            ue_context = self.get_unreal_context()
        except EnvironmentError:
            return

        self._add_ue_build(prompt_file)
        self._add_ue_context(prompt_file, ue_context)

    def _add_perforce(self, prompt_file):
        try:
            self.get_unreal_context()
        except EnvironmentError:
            return

        print("Perforce")
        perforce_path = Path(__file__).parent / "perforce.md"
        perforce_content = perforce_path.read_text()
        prompt_file.write(perforce_content)
        prompt_file.write("\n")

    def _get_work_dir(self):
        for item in (Path(), *Path().resolve().parents):
            if (item / ".git").is_dir():
                return item

        try:
            ue_context = self.get_unreal_context()
            if branch := ue_context.get_branch():
                return branch.get_dir()
        except EnvironmentError:
            pass

    def main(self):
        if work_dir := self.args.workdir or self._get_work_dir():
            os.chdir(work_dir)

        for item in (Path(), *Path().resolve().parents):
            if (item / "GenerateProjectFiles.bat").is_file():
                break
        else:
            if "FLOW_SID" in os.environ:
                del os.environ["FLOW_SID"]

        self.print_info("Building prompt")
        prompt_file = tempfile.NamedTemporaryFile(mode='w', delete=True, delete_on_close=False)

        prompt_file.write("- You are a ushell user\n\n")
        self._add_tools(prompt_file)
        self._add_ue(prompt_file)
        self._add_perforce(prompt_file)

        prompt_file.close()

        args = ("--append-system-prompt-file", prompt_file.name)

        perm_mode = "bypassPermissions" if self.args.danger else "auto"

        args = (*args, "--permission-mode", perm_mode)
        if self.args.resume:
            args = (*args, "--resume")

        self.print_info("Launching claude")
        cmd = (
            "claude",
            *args,
            *self.args.toolargs,
        )

        env = os.environ.copy()
        env["MSYS2_ARG_CONV_EXCL"] = "*"
        sp.run(cmd, env=env)
