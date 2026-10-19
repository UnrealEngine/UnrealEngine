WhyInclude (Engine/Extras/WhyInclude)
=====================================

What this is
------------
WhyIncludeService answers dependency questions about an Unreal target (who needs this header and why, what a module
really uses, what an include, module dependency or file move would cost or save) from the records the WhyInclude
analyzer writes during an IWYU build, the .wio files. It is an MCP server: an agent such as Claude Code starts it
and calls its tools.

  WhyIncludeService.bat / .sh  launcher: runs WhyIncludeService.dll on the engine's bundled .NET
  WhyIncludeService.dll ...    the service (the .wio reader compiled in) and the dependencies the bundled .NET does not
                               carry (with .pdb files)
  WhyInclude.Ubt.dll           loaded by UnrealBuildTool -Mode=IWYU: the target's WhyInclude.json and the service notify
  unreal.json                  the analyzer's Unreal project options (WHYINCLUDE_PROJECT_OPTIONS default)
  service-project.json         the service's Unreal codebase config (WHYINCLUDE_SERVICE_PROJECT default)
  built-from.txt               the WhyInclude commit, the build commands and every file's sha256 and size

The loop
--------
1. Build the target in IWYU mode; this writes a .wio per compile unit and the target's manifest:

     Engine\Build\BatchFiles\RunUBT.bat BlankProgram Win64 Development -Mode=IWYU

   writes Engine/Intermediate/Build/Win64/x64/BlankProgramIWYU/Development/BlankProgram.WhyInclude.json
   (in general Intermediate/Build/<Platform>/<Arch>/<Target>IWYU/<Configuration>/<Target>.WhyInclude.json). Without
   -Write nothing in the source tree changes.

2. Start the service on that manifest; --target <Name>=<manifest> is repeatable, one per target. For Claude Code:

     claude mcp add whyinclude -- cmd /c D:\UE\Engine\Extras\WhyInclude\WhyIncludeService.bat --target BlankProgram=D:\UE\Engine\Intermediate\Build\Win64\x64\BlankProgramIWYU\Development\BlankProgram.WhyInclude.json

   or the same as a project-scoped .mcp.json (claude mcp add --scope project writes it):

     {
       "mcpServers": {
         "whyinclude": {
           "command": "cmd",
           "args": ["/c", "D:/UE/Engine/Extras/WhyInclude/WhyIncludeService.bat",
                    "--target", "BlankProgram=D:/UE/Engine/Intermediate/Build/Win64/x64/BlankProgramIWYU/Development/BlankProgram.WhyInclude.json"]
         }
       }
     }

   On Linux and Mac use WhyIncludeService.sh as the command (no cmd /c). D:\UE stands for your engine root.

3. Edit source, then run step 1 again. UBT re-analyzes only what changed and notifies the running service, which
   refreshes those records before the build returns (-NoWhyIncludeNotify skips the notify, -WhyIncludeNotifyTimeout=<s>
   bounds the wait, 120 s by default; the service's --no-notify turns its side off).

4. Iterating on one header: the slice tool (query line "slice file:<header> out=<dir>/<Name>.WhyInclude.json",
   includers=1 to keep the header's includers too) writes a small manifest of only the units that header's questions
   read; start a second service with --target <Name>=<that file> and it loads in seconds. Answers on a slice lead with
   its scope: includer-side effects are not checked there.

Options
-------
WhyIncludeService.bat --help prints the full usage and the query-line verbs. The launcher passes every argument
through and prints nothing to stdout, which belongs to the MCP client. Its defaults: WHYINCLUDE_PROJECT_OPTIONS =
unreal.json and WHYINCLUDE_SERVICE_PROJECT = service-project.json from this folder, when unset; --project-options
<file> or --service-project <file> on the command line wins over either variable. Loaded targets are cached as
packs under %LOCALAPPDATA%\WhyIncludeService\packs (--pack-cache <dir>, --no-pack-cache), so a restart on unchanged
.wio files is fast.

Fallback
--------
UnrealBuildTool -Mode=IWYU analyzes with WhyInclude when Engine/Binaries/<HostPlatform>/WhyInclude/WhyInclude[.exe]
exists and this folder's WhyInclude.Ubt.dll loads with the API version that UnrealBuildTool expects. If the dll is
missing or does not load, UBT logs the warning "Not analyzing with WhyInclude: <reason>" and uses
include-what-you-use, as it does with UE_IWYU_USE_INCLUDE_WHAT_YOU_USE=1.

.NET
----
The service is a framework-dependent .NET 10 build: the launcher runs it with the engine's bundled runtime,
Engine/Binaries/ThirdParty/DotNet/10.0/<platform>/dotnet (win-x64, win-arm64, linux-x64, linux-arm64, mac-x64,
mac-arm64), and fails with a message on stderr when that is not synced. No separate .NET install is needed. Hosting,
configuration, logging and dependency injection come from that runtime's Microsoft.AspNetCore.App shared framework,
and the MCP stdio server is the service's own; this folder ships only what the bundle does not have:
System.IO.Hashing.
