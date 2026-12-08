rem TODO: check if this is under UE_SDKS_ROOT ?
set CurrentFolder=%~dp0
echo %CurrentFolder%

set OutputEnvVarsFolder=%~dp0..\
del "%OutputEnvVarsFolder%OutputEnvVars.txt"

pushd %CurrentFolder%\emsdk
call emsdk_env.bat
popd

echo EMSDK=%EMSDK%>>"%OutputEnvVarsFolder%OutputEnvVars.txt"
echo EMSDK_NODE=%EMSDK_NODE%>>"%OutputEnvVarsFolder%OutputEnvVars.txt"
echo EMSDK_PYTHON=%EMSDK_PYTHON%>>"%OutputEnvVarsFolder%OutputEnvVars.txt"