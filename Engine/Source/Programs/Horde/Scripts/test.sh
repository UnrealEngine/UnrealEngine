#!/bin/bash
# Run tests (run from Dockerfile), forwarding MSBuild arguments from the image build.

export UE_DOTNET_VERSION=net10.0

# Start Redis and MongoDB in the background for tests to use. The Dockerfile mounts
# mongoRootDir as tmpfs for this build step, so durability only adds overhead here.
redis-server --save "" --appendonly no --daemonize yes --databases 3000 || exit 1
mongoRootDir=/tmp/mongodb
mongoDbDir="$mongoRootDir/db"
mkdir -p "$mongoDbDir"
mongod \
	--noauth \
	--quiet \
	--fork \
	--dbpath "$mongoDbDir" \
	--logpath "$mongoRootDir/mongod.log" \
	--syncdelay 0 \
	--journalCommitInterval 500 \
	--setParameter diagnosticDataCollectionEnabled=false \
	--setParameter storageEngineConcurrentReadTransactions=128 \
	--setParameter storageEngineConcurrentWriteTransactions=128 \
	|| exit 1

testSolution=$(mktemp Source/Programs/Horde/HordeServer.Tests.XXXXXX.slnx)
trap 'rm -f "$testSolution"' EXIT
cat > "$testSolution" <<'EOF'
<Solution>
  <Project Path="../Shared/EpicGames.BuildGraph.Tests/EpicGames.BuildGraph.Tests.csproj" />
  <Project Path="../Shared/EpicGames.Core.Tests/EpicGames.Core.Tests.csproj" />
  <Project Path="../Shared/EpicGames.Horde.Tests/EpicGames.Horde.Tests.csproj" />
  <Project Path="../Shared/EpicGames.IoHash.Tests/EpicGames.IoHash.Tests.csproj" />
  <Project Path="../Shared/EpicGames.Redis.Tests/EpicGames.Redis.Tests.csproj" />
  <Project Path="../Shared/EpicGames.Serialization.Tests/EpicGames.Serialization.Tests.csproj" />
  <Project Path="HordeServer.Tests/HordeServer.Tests.csproj" />
  <Project Path="Plugins/Analytics/HordeServer.Analytics.Tests/HordeServer.Analytics.Tests.csproj" />
  <Project Path="Plugins/Build/HordeServer.Build.Tests/HordeServer.Build.Tests.csproj" />
  <Project Path="Plugins/Compute/HordeServer.Compute.Tests/HordeServer.Compute.Tests.csproj" />
  <Project Path="Plugins/Experimental/HordeServer.Experimental.Tests/HordeServer.Experimental.Tests.csproj" />
  <Project Path="Plugins/Lore/HordeServer.Lore.Tests/HordeServer.Lore.Tests.csproj" />
  <Project Path="Plugins/PerformanceTrends/HordeServer.PerformanceTrends.Tests/HordeServer.PerformanceTrends.Tests.csproj" />
  <Project Path="Plugins/Secrets/HordeServer.Secrets.Tests/HordeServer.Secrets.Tests.csproj" />
  <Project Path="Plugins/Storage/HordeServer.Storage.Tests/HordeServer.Storage.Tests.csproj" />
  <Project Path="Plugins/Tools/HordeServer.Tools.Tests/HordeServer.Tools.Tests.csproj" />
</Solution>
EOF

args=("test")
if [ "$code_coverage" = "true" ]; then
	# Launch 'dotnet test' through bash rather than with cover-dotnet.
	# Introduced as a workaround for a possible hang due to dotcover's injected data collector.
	# Build servers are shut down afterwards because dotCover waits for every process it launched.
	args=(dotcover cover --TargetExecutable=/bin/bash --TargetWorkingDir="$PWD" --output=/tmp/HordeServer.Tests.dcvr --filters="+:EpicGames*;+:Horde*;-:*.Tests" -- -c 'dotnet test "$@"; result=$?; dotnet build-server shutdown > /dev/null; exit $result' bash)
fi
dotnet "${args[@]}" "$testSolution" "$@" -maxCpuCount --blame-hang-timeout 5m --blame-hang-dump-type mini --logger 'console;verbosity=normal' || exit 1

mkdir /tmp/dotcover-report
touch /tmp/empty
if [ "$code_coverage" = "true" ]; then
	dotnet dotcover merge --source=/tmp/*.dcvr --output=/tmp/dotcover-merged.dcvr
	dotnet dotcover report --source=/tmp/dotcover-merged.dcvr --output=/tmp/dotcover-report/report.html:/tmp/dotcover-report/report.json --reportType=HTML,JSON
	if [ -z "$(ls -A /tmp/dotcover-report)" ]; then
		echo "Warning: dotCover generated no coverage report; dotcover-report.zip will be empty."
	fi
	zip -r /tmp/dotcover-report/dotcover-report.zip /tmp/dotcover-report
fi
