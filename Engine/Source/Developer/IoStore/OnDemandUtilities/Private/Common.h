// Copyright Epic Games, Inc. All Rights Reserved.

#include "Containers/BitArray.h"
#include "Containers/StringView.h"

namespace UE::IoStore::Tool { class FContext; }
namespace UE::IoStore::Serialization::V2 { struct FOnDemandContainerTocView; }
struct FKeyChain;

namespace UE::IoStore::Tool::Common
{

////////////////////////////////////////////////////////////////////////////////
FKeyChain LoadCryptoKeys(const FContext& Context);

/**
 * Whether each of the container's partitions was uploaded. A partition holding only chunks attached to the TOC is not
 * uploaded, since clients read those chunks from the TOC. The view must be read with EOnDemandTocReaderOptions::ReadAttachedChunks,
 * only the attached chunk entries are used.
 */
TBitArray<> GetUploadedPartitions(const Serialization::V2::FOnDemandContainerTocView& Container);

} // namespace UE::IoStore::Tool::Common
