// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Math/MathFwd.h"
#include "Misc/Attribute.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtr.h"

class FRenderTarget;
class FSceneInterface;
class FStructOnScope;
class IDetailCustomization;
class IPropertyTypeCustomization;
class ISequencer;
class SWidget;
class UK2Node;
class UMovieScene;
class UMovieSceneSection;
class UMovieSceneSequence;
class UObject;
enum class EThumbnailQuality : uint8;
struct FMinimalViewInfo;
struct FMovieSceneObjectBindingID;
struct FPostProcessSettings;
template <typename NumericType> struct INumericTypeInterface;

struct FKeyEditData
{
	TSharedPtr<FStructOnScope> KeyStruct;
	TWeakObjectPtr<UMovieSceneSection> OwningSection;
	/** Channel's actual owning UObject (e.g. a decoration). Falls back to OwningSection for section-owned channels. */
	TWeakObjectPtr<UObject> OwningObject;
};

/**
 * Factory functionality that Sequencer uses from MovieSceneTools without linking its exports.
 * MovieSceneTools registers its implementation in StartupModule and unregisters (nullptr) in ShutdownModule.
 */
class ISequencerToolsProvider
{
public:
	virtual ~ISequencerToolsProvider() = default;

	virtual TSharedRef<IDetailCustomization> CreateSectionDetailsCustomization(TSharedPtr<INumericTypeInterface<double>> NumericTypeInterface, TWeakObjectPtr<UMovieScene> MovieScene) = 0;
	virtual TSharedRef<IPropertyTypeCustomization> CreateConditionCustomization(TWeakObjectPtr<UMovieSceneSequence> Sequence, TWeakPtr<ISequencer> Sequencer) = 0;
	virtual TSharedRef<IPropertyTypeCustomization> CreateDirectorBlueprintConditionCustomization(UMovieScene* MovieScene) = 0;
	virtual TSharedRef<IPropertyTypeCustomization> CreateDecorationContainerCustomization() = 0;
	virtual TSharedRef<IPropertyTypeCustomization> CreateFrameNumberDetailsCustomization(TWeakPtr<ISequencer> Sequencer) = 0;

	/** Registers the object binding ID property type customization against the given sequencer. */
	virtual void BindObjectBindingIDCustomization(TSharedRef<ISequencer> Sequencer) = 0;

	/** Creates a UK2Node_GetSequenceBinding template node initialized with the given sequence and binding. */
	virtual UK2Node* CreateGetSequenceBindingNodeTemplate(UMovieSceneSequence* RootSequence, const FMovieSceneObjectBindingID& BindingID, UObject* Outer) = 0;

	/** Creates an SKeyEditInterface widget. */
	virtual TSharedRef<SWidget> CreateKeyEditWidget(TSharedRef<ISequencer> Sequencer, TAttribute<FKeyEditData> EditData) = 0;

	/** Renders the thumbnail's render target in the given scene. */
	virtual void DrawViewportThumbnail(
		FRenderTarget& ThumbnailRenderTarget,
		const FIntPoint& RenderTargetSize,
		FSceneInterface& Scene,
		const FMinimalViewInfo& ViewInfo,
		EThumbnailQuality Quality,
		const FPostProcessSettings* OverridePostProcessSettings = nullptr
		) = 0;
};

SEQUENCER_API void SetSequencerToolsProvider(ISequencerToolsProvider* InProvider);

/**
 * Lazy-loads the MovieSceneTools module on first use so callers work regardless of load order.
 * May still return null (e.g. during engine shutdown); callers must guard.
 */
SEQUENCER_API ISequencerToolsProvider* GetSequencerToolsProvider();
