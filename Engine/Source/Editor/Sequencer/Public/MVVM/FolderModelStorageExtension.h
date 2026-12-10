// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/ObjectKey.h"
#include "MVVM/ViewModels/ViewModel.h"
#include "MVVM/Extensions/DynamicExtensionContainer.h"
#include "EventHandlers/ISequenceDataEventHandler.h"

#define UE_API SEQUENCER_API

class UMovieSceneFolder;

namespace UE
{
namespace Sequencer
{

class FFolderModel;
class FSequenceModel;

class FFolderModelStorageExtension
	: public IDynamicExtension
	, private UE::MovieScene::TIntrusiveEventHandler<UE::MovieScene::ISequenceDataEventHandler>
{
public:

	UE_SEQUENCER_DECLARE_VIEW_MODEL_TYPE_ID_API(UE_API, FFolderModelStorageExtension)

	UE_API FFolderModelStorageExtension();

	UE_API virtual void OnCreated(TSharedRef<FViewModel> InWeakOwner) override;
	UE_API virtual void OnReinitialize() override;

	UE_API TSharedPtr<FFolderModel> CreateModelForFolder(UMovieSceneFolder* InFolder, TSharedPtr<FViewModel> DesiredParent = nullptr);

	UE_API TSharedPtr<FFolderModel> FindModelForFolder(UMovieSceneFolder* InFolder) const;

private:

	UE_API void OnRootFolderAdded(UMovieSceneFolder*) override;
	UE_API void OnRootFolderRemoved(UMovieSceneFolder*) override;

private:

	TMap<FObjectKey, TWeakPtr<FFolderModel>> FolderToModel;

	FSequenceModel* OwnerModel;
};

} // namespace Sequencer
} // namespace UE

#undef UE_API
