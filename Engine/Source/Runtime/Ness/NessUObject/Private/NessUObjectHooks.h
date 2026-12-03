// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Ness/NessUObjectHooksInternal.h"

#if UE_WITH_NESS

#include "NessBindUECore.h"
#include "NessLinker.h"
#include "NessUObjectLoad.h"

class FArchive;
class UObject;

namespace Ness::UE
{

class FLoadingHooks
{
	UE_NONCOPYABLE(FLoadingHooks);
public:
	struct FState;

							~FLoadingHooks() = default;
							FLoadingHooks(FState&& State, int64 PacketPos=-1);
	[[nodiscard]] bool		MatchSchemas() const;
	void					Prepare();
	bool					OnSerializeProperties(FArchive& Archive, UObject* Object);
	bool					OnSerializeObject(FArchive& Archive, UObject* Object);

private:
	FLinkerResolver			Resolver;
	FPackageBatchLoader		BatchLoader;
};

struct FLoadingHooks::FState
{
	FLinkerLoad&							LinkerLoad;
	TPair<FSensitiveName, FSensitiveName>	NameRemap;
};

} // namespace Ness::UE

#endif // UE_WITH_NESS
