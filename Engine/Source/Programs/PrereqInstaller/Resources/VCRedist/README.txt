Please see https://docs.microsoft.com/en-us/cpp/windows/latest-supported-vc-redist for latest installer.

Update version numbers to match in:
Engine\Source\Programs\Windows\BootstrapPackagedGame\Private\BootstrapPackagedGame.cpp

Copy redist files from:
C:\Program Files\Microsoft Visual Studio\2022\Professional\VC\Redist\MSVC\<version>\x64\Microsoft.VC143.CRT\
C:\Program Files\Microsoft Visual Studio\2022\Professional\VC\Redist\MSVC\<version>\arm64\Microsoft.VC143.CRT\
to:
Engine\Binaries\ThirdParty\AppLocalDependencies\Win64\x64\Microsoft.VC.CRT\
Engine\Binaries\ThirdParty\AppLocalDependencies\Win64\arm64\Microsoft.VC.CRT\

Copy ucrt files from:
C:\Program Files (x86)\Windows Kits\10\Redist\<version>\ucrt\DLLs\x64\
C:\Program Files (x86)\Windows Kits\10\Redist\<version>\ucrt\DLLs\arm64\
to:
Engine\Binaries\ThirdParty\AppLocalDependencies\Win64\UCRT\x64\
Engine\Binaries\ThirdParty\AppLocalDependencies\Win64\UCRT\arm64\

