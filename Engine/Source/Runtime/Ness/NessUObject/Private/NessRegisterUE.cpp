// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NessRegisterUE.h"
#include "NessUObjectGlobals.h"
#include "UObject/UObjectBase.h" // UE_WITH_DELAY_REGISTERED_MODULES

namespace Ness::UE::Macro
{

FType IndexModuleType(FAnsiStringView ScriptPackage, FAnsiStringView Name)
{
	return { GIds.Indexer.MakeScope(FName(ScriptPackage)), GIds.Indexer.MakeTypename(FName(Name)) };
}

FEnumId DeclareEnum(FEnumId Id, EEnumMode Mode, ELeafWidth Width, TConstArrayView<FEnumerator> Enumerators)
{
	GUE.Enums.Declare(Id, GIds.Indexer.Resolve(Id), Mode, Width, Enumerators, EEnumAliases::Fail);
	return Id;
}

void CheckSchemaBound(FBindId Id)
{
#if IS_MONOLITHIC && UE_WITH_DELAY_REGISTERED_MODULES
	static constexpr const TCHAR* Cause = TEXT("Its module might not be loaded yet. Delaying compiled-in types of unloaded modules, "
		"see SetDelayCompiledInTypesOfUnloadedModules(), isn't supported by statically registered Ness bindings.");
#else
	static constexpr const TCHAR* Cause = TEXT("Its static registration was bound too early.");
#endif
	checkf(GUE.Schemas.FindStruct(Id), TEXT("'%s' must be schema-bound before a custom binding can replace or extend its schema binding, "
		"but its reflected type isn't registered yet. %s"), *GIds.Debug.Print(Id), Cause);
}

} // namespace Ness::UE::Macro