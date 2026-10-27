@echo off
setlocal enabledelayedexpansion

pushd "%~dp0\..\..\..

for /f "tokens=1" %%A in ('p4 where . ^| findstr /c:"//"') do (
    set p4Path=%%A
)
echo P4 engine Path: !p4Path!

p4 sync !p4Path!/Binaries/DotNET/CsvTools/...
p4 sync !p4Path!/Source/Programs/CSVTools/...
rem Shared build props imported by CSVTools/Directory.Build.props
p4 sync !p4Path!/Source/Programs/Shared/UnrealEngine.csproj.props !p4Path!/Source/Programs/Shared/UnrealEngine.CSharp.targets !p4Path!/Source/Programs/Shared/MetaData.cs
rem Root MSBuild props, including the central package versions
p4 sync ../Directory.Packages.props ../Directory.Build.props ../Directory.Build.targets
popd