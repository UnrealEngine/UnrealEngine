#!/bin/sh
# Runs WhyIncludeService, an MCP server on stdin/stdout, on the engine's bundled .NET with all arguments passed through.
# Prints nothing of its own to stdout, which belongs to the MCP client; errors go to stderr. Not yet tested on Linux or Mac.
# The unreal.json and service-project.json beside this file are the defaults of WHYINCLUDE_PROJECT_OPTIONS and
# WHYINCLUDE_SERVICE_PROJECT; a set (non-empty) variable or --project-options / --service-project on the command line wins.
Here=$(cd "$(dirname "$0")" && pwd)
if [ -z "${WHYINCLUDE_PROJECT_OPTIONS:-}" ] && [ -f "$Here/unreal.json" ]; then
	WHYINCLUDE_PROJECT_OPTIONS="$Here/unreal.json"
	export WHYINCLUDE_PROJECT_OPTIONS
fi
if [ -z "${WHYINCLUDE_SERVICE_PROJECT:-}" ] && [ -f "$Here/service-project.json" ]; then
	WHYINCLUDE_SERVICE_PROJECT="$Here/service-project.json"
	export WHYINCLUDE_SERVICE_PROJECT
fi
case "$(uname -s)" in
	Linux) Os=linux ;;
	Darwin) Os=mac ;;
	*) echo "WhyIncludeService: no bundled .NET for $(uname -s)" >&2; exit 1 ;;
esac
case "$(uname -m)" in
	x86_64|amd64) Arch=x64 ;;
	arm64|aarch64) Arch=arm64 ;;
	*) echo "WhyIncludeService: no bundled .NET for $(uname -m)" >&2; exit 1 ;;
esac
Dotnet="$Here/../../Binaries/ThirdParty/DotNet/10.0/$Os-$Arch/dotnet"
if [ ! -x "$Dotnet" ]; then
	echo "WhyIncludeService: $Dotnet does not exist; sync Engine/Binaries/ThirdParty/DotNet" >&2
	exit 1
fi
exec "$Dotnet" "$Here/WhyIncludeService.dll" "$@"
