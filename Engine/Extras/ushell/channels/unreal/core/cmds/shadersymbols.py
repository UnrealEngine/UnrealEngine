# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import os
import tempfile
import subprocess
import unreal
import unreal.cmdline
import unrealcmd

#-------------------------------------------------------------------------------
class ShaderSymbols(unrealcmd.Cmd):
    """ Retrieves shader symbol blobs from the DDC using ShaderSymbolTool, then regenerates any that miss
    with the CookShaders commandlet unless --nofallback is set. """
    infofile     = unrealcmd.Arg(str, "Path to the build's ShaderSymbols.info manifest")
    outputdir    = unrealcmd.Arg(str, "Directory to write retrieved symbol files into")
    extraargs    = unrealcmd.Arg([str], "Additional arguments (after --) forwarded to both ShaderSymbolTool and CookShaders")
    hashes       = unrealcmd.Opt("", "Comma-separated symbol hashes to retrieve")
    hashesfile   = unrealcmd.Opt("", "File of symbol hashes to retrieve, one per line")
    nofallback   = unrealcmd.Opt(False, "Only retrieve from the DDC; do not regenerate misses with CookShaders")

    def _complete_path(self, prefix, *, dirs_only=False):
        prefix = prefix or "."
        for item in os.scandir(prefix):
            if item.is_dir():
                yield item.name + "/"
            elif not dirs_only and item.is_file():
                yield item.name

    def complete_infofile(self, prefix):
        yield from self._complete_path(prefix)

    def complete_outputdir(self, prefix):
        yield from self._complete_path(prefix, dirs_only=True)

    def complete_hashesfile(self, prefix):
        yield from self._complete_path(prefix)

    @unrealcmd.Cmd.summarise
    def main(self):
        project = self.get_unreal_context().get_project()
        if not project:
            self.print_error("An active project is required")
            return False

        if not self.args.hashes and not self.args.hashesfile:
            self.print_error("Provide --hashes or --hashesfile")
            return False

        # mkstemp creates the file empty; the tool only writes it when symbols miss, so an empty file
        # afterwards means full success (or a failure unrelated to retrieval).
        fd, misses_path = tempfile.mkstemp(prefix="shadersymbols_", suffix=".misses")
        os.close(fd)
        try:
            # Run ShaderSymbolTool via '_run program'. --build invokes UBT, which incrementally rebuilds
            # the tool only when it is out of date.
            tool_argv = ["_run", "program", "ShaderSymbolTool", "development", "--build"]
            tool_argv += [
                "--",
                str(project.get_path()),
                "-infofile=" + self.args.infofile,
                "-outputdir=" + self.args.outputdir,
                "-missesfile=" + misses_path,
            ]
            if self.args.hashes:
                tool_argv.append("-hashes=" + self.args.hashes)
            if self.args.hashesfile:
                tool_argv.append("-hashesfile=" + self.args.hashesfile)
            tool_argv += unreal.cmdline.read_ueified(*self.args.extraargs)

            tool_result = subprocess.run(tool_argv).returncode

            with open(misses_path, "rt") as misses:
                missing = [line.strip() for line in misses if line.strip()]

            if not missing:
                return tool_result

            if self.args.nofallback:
                self.print_warning(f"{len(missing)} symbol(s) missing from the DDC; fallback disabled")
                return 1

            return self._regenerate(len(missing), misses_path)
        finally:
            try: os.remove(misses_path)
            except OSError: pass

    def _regenerate(self, count, misses_path):
        self.print_info(f"Regenerating {count} missing symbol(s) with CookShaders")

        # One commandlet invocation, filtered to the missing hashes; CookShaders infers the shader format
        # and target platform from the info file header, and cooks global shaders only when a filtered
        # entry is a global (so -noglobals must not be passed, or requested globals would be skipped).
        cook_argv = [
            "_run", "commandlet", "CookShaders", "--",
            "-infoFile=" + self.args.infofile,
            "-ShaderSymbolsExport=" + self.args.outputdir,
            "-filterFile=" + misses_path,
        ]
        cook_argv += unreal.cmdline.read_ueified(*self.args.extraargs)
        return 1 if subprocess.run(cook_argv).returncode != 0 else 0
