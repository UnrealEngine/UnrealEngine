// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	DlgBuildProgress.h: UnrealEd dialog for displaying map build progress and cancelling builds.
=============================================================================*/

#pragma once

#include "CoreMinimal.h"
#include "Input/Reply.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/Layout/SBorder.h"

class SBuildProgressWidget : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS( SBuildProgressWidget ) {}
	SLATE_END_ARGS()

	SBuildProgressWidget();
	~SBuildProgressWidget();
	void Construct( const FArguments& InArgs );

	/**
	 * Progress Control Callbacks
	 */
	FText OnGetProgressText() const;
	FText OnGetBuildTimeText() const;
	TOptional<float> OnGetProgressFraction() const;


	/** The type of build that is occurring. */
	enum EBuildType
	{
		/** Do not know what is being built... */
		BUILDTYPE_Unknown,
		/** Geometry is being built. */
		BUILDTYPE_Geometry,
		/** Lighting is being built. */
		BUILDTYPE_Lighting,
		/** Paths are being built. */
		BUILDTYPE_Paths,
		/** HLODs are being built */
		BUILDTYPE_HLODs,
		/** Minimap is being built */
		BUILDTYPE_Minimap,
		/** Landscape Spline Meshes are being built */
		BUILDTYPE_LandscapeSplineMeshes,
		/** Texture streaming data is being built */
		BUILDTYPE_TextureStreaming, 
		/** Virtual texture data is being built */
		BUILDTYPE_VirtualTexture,
		/** All Landscape is being built*/
		BUILDTYPE_AllLandscape,
	};

	/** The various issues that can occur. */
	enum EBuildIssueType
	{
		/** A critical error has occurred. */
		BUILDISSUE_CriticalError,
		/** An error has occurred. */
		BUILDISSUE_Error,
		/** A warning has occurred. */
		BUILDISSUE_Warning
	};
	
	/**
	 *	Sets the current build type.
	 *	@param	InBuildType		The build that is occurring.
	 */
	void SetBuildType(EBuildType InBuildType);
	
	void UpdateProgressText();

	/**
	 * Sets the text that describes what part of the build we are currently on.
	 *
	 * @param StatusText	Text to set the status label to.
	 */
	void SetBuildStatusText( const FText& StatusText );

	/**
	 * Sets the build progress bar percentage.
	 *
	 *	@param InProgressNumerator		Numerator for the progress meter (its current value).
	 *	@param InProgressDenominator	Denominator for the progress meter (its range).
	 */
	void SetBuildProgressPercent( int32 InProgressNumerator, int32 InProgressDenominator );

	void MarkBuildStartTime();

	/** The elapsed build time on its own, with no label or estimate around it. */
	FText BuildElapsedTimeText() const;

	/** False for BUILDTYPE_Paths only, whose wait loop neither polls GetMapBuildCancelled nor tolerates a message pump. */
	bool CanCancelBuild() const;

private:
	/** The one place elapsed time is computed, so nothing can measure it from a different point. */
	FTimespan GetElapsedBuildTime() const;

	/** Empty unless the button is disabled, when it gives the reason. */
	FText OnGetStopBuildToolTipText() const;

	/**
	 * Callback for the Stop Build button, stops the current build.
	 */
	FReply OnStopBuild();

	/** Numerator and denominator of the progress fraction. OnGetProgressFraction draws a marquee unless both are above zero. */
	int32 ProgressNumerator = 0;
	int32 ProgressDenominator = 0;

	/** Displays some status info about the build. */
	FText BuildStatusText;

	FText ProgressStatusText;

	/** The stop build button has been pressed*/
	bool bStoppingBuild = false;

	FDateTime BuildStartTime = FDateTime::Now();

	/** The type of build that is currently occurring. */
	EBuildType BuildType = BUILDTYPE_Unknown;
};
