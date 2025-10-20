// Copyright Epic Games, Inc. All Rights Reserved.

#include "CookTypes.h"

#include "Misc/Guid.h"

namespace UE::Cook
{

// Change CookIncrementalVersion to a new guid when all packages in an incremental cook need to be invalidated
FGuid CookIncrementalVersion(0xA42C52BE, 0x13E84181, 0xB025A1AF, 0xB33E6EC2);

}
