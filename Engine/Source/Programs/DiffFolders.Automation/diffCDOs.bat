@echo off

echo Running First iteration (will take ~5 minutes)
.\Engine\Binaries\Win64\UnrealEditor.exe .\FortniteGame\FortniteGame.uproject -run=DumpArchetypeInfo test_001

echo Running Second iteration
.\Engine\Binaries\Win64\UnrealEditor.exe .\FortniteGame\FortniteGame.uproject -run=DumpArchetypeInfo test_002

echo Diffing the two tests
@echo on
call.\RunUAT.bat DiffFolders -FirstRunFolder=".\FortniteGame\Saved\Temp\test_001" -SecondRunFolder=".\FortniteGame\Saved\Temp\test_002"
echo Done!