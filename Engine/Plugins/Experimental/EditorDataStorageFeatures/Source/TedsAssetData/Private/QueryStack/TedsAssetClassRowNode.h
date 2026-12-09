// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "DataStorage/CommonTypes.h"
#include "Elements/Framework/TypedElementRowHandleArray.h"
#include "Misc/Timespan.h"
#include "TedsRowQueryResultsNode.h"
#include "UObject/TopLevelAssetPath.h"

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
} // namespace UE::Editor::DataStorage

namespace UE::Editor::AssetData
{
	/**
	 * Lists the Content Browser asset rows whose asset class is one of the root classes or derives from one.
	 */
	class FAssetClassRowNode final : public DataStorage::QueryStack::FRowQueryResultsNode
	{
	public:
		FAssetClassRowNode(DataStorage::ICoreProvider& Storage, const TArray<FTopLevelAssetPath>& RootClasses);
		virtual ~FAssetClassRowNode() override = default;

	protected:
		virtual void RefreshInternal(FTimespan AllottedTime, DataStorage::FRowHandleArray& TargetRows) override;

	private:
		TSet<FTopLevelAssetPath> AssetClasses;
	};
} // namespace UE::Editor::AssetData
