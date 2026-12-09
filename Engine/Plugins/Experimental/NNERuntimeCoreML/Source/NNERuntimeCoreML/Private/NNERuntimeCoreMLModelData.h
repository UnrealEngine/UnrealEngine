// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Misc/Guid.h"
#include "NNERuntimeCoreMLUtils.h"

namespace UE::NNERuntimeCoreML::Private
{
	enum class EModelType : uint8
	{
		MLModel,
		MLPackage,
		MLModelC
	};

	class FModelData
	{
	public:

		static constexpr uint32 FormatMagic = uint32('C') | (uint32('O') << 8) | (uint32('M') << 16) | (uint32('L') << 24);
		static constexpr uint32 OldestCompatibleVersion = 4;
		static constexpr uint32 LatestVersion = 4;

		EModelType ModelType = EModelType::MLModel;

		FModelDescription ModelDescription;

		FGuid FileId;
		
		// Non-owning view into file data. On saving, copy of file data is written. When loading, points to source passed to Load().
		TConstArrayView64<uint8> FileDataView;

		// Tries to load FModelData from serialized buffer.
		// Returns true if loading was successful and the serialized buffer has a valid format and compatible version
		bool Load(TConstArrayView64<uint8> InData);

		bool Store(TArray64<uint8>& OutData);
	};
}
