@echo off

echo Running First iteration (will take ~5 minutes)
.\Engine\Binaries\Win64\UnrealEditor.exe .\FortniteGame\FortniteGame.uproject -run=DumpArchetypeInfo test_001
timeout /t 300

echo Running Second iteration
.\Engine\Binaries\Win64\UnrealEditor.exe .\FortniteGame\FortniteGame.uproject -run=DumpArchetypeInfo test_002
timeout /t 300

echo Diffing the two runs
@echo on
call.\RunUAT.bat DiffCDOFolders -FirstRunFolder=".\FortniteGame\Saved\Temp\test_001" -SecondRunFolder=".\FortniteGame\Saved\Temp\test_002"
echo Done!