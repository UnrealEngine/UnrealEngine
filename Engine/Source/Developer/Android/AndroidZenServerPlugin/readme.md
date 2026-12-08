Zen server plugin for Android device support
Reverse-forwards Zen Server port to any connected android device

To build the unsigned Win64 DLL, run from this directory in a Visual Studio 2026 Developer PowerShell with the MSVC v145 x64 tools and .NET 10 SDK:

```powershell
msbuild AndroidZenServerPlugin.sln -t:ZenServerAdapter -p:Platform=x64 -p:Configuration=Release
dotnet publish AndroidPortForwarder/AndroidPortForwarder.csproj -c Release -r win-x64 -p:Platform=x64 "-p:SolutionDir=$($PWD.Path)/"
```
