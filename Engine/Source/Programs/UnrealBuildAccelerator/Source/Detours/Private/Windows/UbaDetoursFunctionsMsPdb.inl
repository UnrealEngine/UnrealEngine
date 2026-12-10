// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// With /FS (and /ZI) mspdb140.dll in cl.exe sends the pdb path to mspdbsrv.exe, which runs undetoured and opens the file itself, so it can't open vfs paths.
// Signatures from microsoft-pdb langapi/include/pdb.h
using PDBOpen2WFunc = BOOL __cdecl(const wchar_t* wszPDB, const char* szMode, long* pec, wchar_t* wszError, size_t cchErrMax, void** pppdb);
using PDBOpenEx2WFunc = BOOL __cdecl(const wchar_t* wszPDB, const char* szMode, long cbPage, long* pec, wchar_t* wszError, size_t cchErrMax, void** pppdb);
using PDBOpenValidate4Func = BOOL __cdecl(const wchar_t* wszPDB, const char* szMode, const GUID* pcsig70, unsigned long sig, unsigned long age, long* pec, wchar_t* wszError, size_t cchErrMax, void** pppdb);
PDBOpen2WFunc* True_PDBOpen2W;
PDBOpenEx2WFunc* True_PDBOpenEx2W;
PDBOpenValidate4Func* True_PDBOpenValidate4;

static const wchar_t* DevirtualizePdbPath(StringBufferBase& out, const wchar_t* path)
{
	if (!path || !FixPath(out, path) || !DevirtualizePath(out))
		return path;
	return out.data;
}

BOOL __cdecl Detoured_PDBOpen2W(const wchar_t* wszPDB, const char* szMode, long* pec, wchar_t* wszError, size_t cchErrMax, void** pppdb)
{
	StringBuffer<> localPath;
	const wchar_t* path = DevirtualizePdbPath(localPath, wszPDB);
	DEBUG_LOG_DETOURED(L"PDBOpen2W", L"%ls (%ls)", wszPDB, path);
	return True_PDBOpen2W(path, szMode, pec, wszError, cchErrMax, pppdb);
}

BOOL __cdecl Detoured_PDBOpenEx2W(const wchar_t* wszPDB, const char* szMode, long cbPage, long* pec, wchar_t* wszError, size_t cchErrMax, void** pppdb)
{
	StringBuffer<> localPath;
	const wchar_t* path = DevirtualizePdbPath(localPath, wszPDB);
	DEBUG_LOG_DETOURED(L"PDBOpenEx2W", L"%ls (%ls)", wszPDB, path);
	return True_PDBOpenEx2W(path, szMode, cbPage, pec, wszError, cchErrMax, pppdb);
}

BOOL __cdecl Detoured_PDBOpenValidate4(const wchar_t* wszPDB, const char* szMode, const GUID* pcsig70, unsigned long sig, unsigned long age, long* pec, wchar_t* wszError, size_t cchErrMax, void** pppdb)
{
	StringBuffer<> localPath;
	const wchar_t* path = DevirtualizePdbPath(localPath, wszPDB);
	DEBUG_LOG_DETOURED(L"PDBOpenValidate4", L"%ls (%ls)", wszPDB, path);
	return True_PDBOpenValidate4(path, szMode, pcsig70, sig, age, pec, wszError, cchErrMax, pppdb);
}
