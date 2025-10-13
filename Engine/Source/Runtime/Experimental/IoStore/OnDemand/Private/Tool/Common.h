// Copyright Epic Games, Inc. All Rights Reserved.

#if defined(UE_WITH_IAS_TOOL)

#include "Containers/StringView.h"

namespace UE::IoStore::Tool { class FContext; }
struct FKeyChain;

namespace UE::IoStore::Tool::Common
{

////////////////////////////////////////////////////////////////////////////////
FKeyChain LoadCryptoKeys(const FContext& Context);

} // namespace UE::IoStore::Tool::Common

#endif // UE_WITH_IAS_TOOL
