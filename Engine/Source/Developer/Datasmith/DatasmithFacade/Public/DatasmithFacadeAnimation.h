// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DatasmithFacadeElement.h"

enum class EDatasmithFacadeCurveInterpMode
{
	Linear,
	Constant,
	Cubic
};

enum class EDatasmithFacadeAnimationTransformType
{
	Translation,
	Rotation,
	Scale
};

enum class EDatasmithFacadeElementAnimationSubType : uint64
{
	BaseAnimation = 0,
	TransformAnimation = 1 << 0,
	VisibilityAnimation = 1 << 1,
	SubsequenceAnimation = 1 << 2,
};

enum class EDatasmithFacadeCompletionMode : uint8
{
	KeepState,
	RestoreState,
	ProjectDefault,
};

enum class EDatasmithFacadeTransformChannels : uint16
{
	None			= 0x000,

	TranslationX 	= 0x001,
	TranslationY 	= 0x002,
	TranslationZ 	= 0x004,
	Translation 	= TranslationX | TranslationY | TranslationZ,

	RotationX 		= 0x008,
	RotationY 		= 0x010,
	RotationZ 		= 0x020,
	Rotation 		= RotationX | RotationY | RotationZ,

	ScaleX 			= 0x040,
	ScaleY 			= 0x080,
	ScaleZ 			= 0x100,
	Scale 			= ScaleX | ScaleY | ScaleZ,

	All				= Translation | Rotation | Scale,
};

class FDatasmithFacadeBaseAnimation : public FDatasmithFacadeElement
{
public:
	DATASMITHFACADE_API bool IsSubType( const EDatasmithFacadeElementAnimationSubType AnimSubType ) const;

	/** Set how the actor should behave once its animation completes */
	DATASMITHFACADE_API void SetCompletionMode(EDatasmithFacadeCompletionMode CompletionMode);

	/** Get how the actor behaves once this animation is complete */
	DATASMITHFACADE_API EDatasmithFacadeCompletionMode GetCompletionMode() const;

#ifdef SWIG_FACADE
protected:
#endif

	DATASMITHFACADE_API explicit FDatasmithFacadeBaseAnimation(
		const TSharedRef<IDatasmithBaseAnimationElement>& InInternalAnimation
	);

	DATASMITHFACADE_API TSharedRef<IDatasmithBaseAnimationElement> GetDatasmithBaseAnimation() const;
};

class FDatasmithFacadeTransformAnimation : public FDatasmithFacadeBaseAnimation
{
public:
	DATASMITHFACADE_API FDatasmithFacadeTransformAnimation(const TCHAR* InName);

	/** Add a frame of the given transform type to the animation */
	DATASMITHFACADE_API void AddFrame(EDatasmithFacadeAnimationTransformType TransformType, int32 FrameNumber, float X, float Y, float Z);

	/** Return the number of frames of the given transform type in the animation */
	DATASMITHFACADE_API int32 GetFramesCount(EDatasmithFacadeAnimationTransformType TransformType) const;

	/** Set the interpolation mode of the given transform type in the animation */
	DATASMITHFACADE_API void SetCurveInterpMode(EDatasmithFacadeAnimationTransformType TransformType, EDatasmithFacadeCurveInterpMode CurveInterpMode);

	/** Get the interpolation mode of the given transform type in the animation */
	DATASMITHFACADE_API EDatasmithFacadeCurveInterpMode GetCurveInterpMode(EDatasmithFacadeAnimationTransformType TransformType) const;

	/** Return the frame of the given transform type at the given index or an invalid frame if the index was out of bounds */
	DATASMITHFACADE_API void GetFrame(EDatasmithFacadeAnimationTransformType TransformType, int32 Index, int32& OutFrameNumber, double& OutX, double& OutY, double& OutZ) const;

	/** Remove the frame of the given transform type at the given index from the animation */
	DATASMITHFACADE_API void RemoveFrame(EDatasmithFacadeAnimationTransformType TransformType, int32 Index);

	/** Gets which channels of this animation will be moved to the animation assets or serialized. All channels are enabled by default */
	DATASMITHFACADE_API EDatasmithFacadeTransformChannels GetEnabledTransformChannels() const;

	/** Sets which channels of this animation will be moved to the animation assets or serialized. All channels are enabled by default */
	DATASMITHFACADE_API void SetEnabledTransformChannels(EDatasmithFacadeTransformChannels Channels);

#ifdef SWIG_FACADE
protected:
#endif

	DATASMITHFACADE_API explicit FDatasmithFacadeTransformAnimation(
		const TSharedRef<IDatasmithTransformAnimationElement>& InInternalAnimation
	);

	DATASMITHFACADE_API TSharedRef<IDatasmithTransformAnimationElement> GetDatasmithTransformAnimation() const;
};

class FDatasmithFacadeVisibilityAnimation : public FDatasmithFacadeBaseAnimation
{
public:
	DATASMITHFACADE_API FDatasmithFacadeVisibilityAnimation(const TCHAR* InName);

	/** Add a frame to the animation */
	DATASMITHFACADE_API void AddFrame(int32 FrameNumber, bool bVisible);

	/** Return the number of frames of the animation */
	DATASMITHFACADE_API int32 GetFramesCount() const;

	/** Set the interpolation mode of the animation */
	DATASMITHFACADE_API void SetCurveInterpMode(EDatasmithFacadeCurveInterpMode CurveInterpMode);

	/** Get the interpolation mode of the animation */
	DATASMITHFACADE_API EDatasmithFacadeCurveInterpMode GetCurveInterpMode() const;

	/** Return the frame of the animation at the given index or an invalid frame if the index was out of bounds */
	DATASMITHFACADE_API void GetFrame(int32 Index, int32& OutFrameNumber, bool& bOutVisible) const;

	/** Remove the frame at the given index from the animation */
	DATASMITHFACADE_API void RemoveFrame(int32 Index);

	/** Sets whether this animation will be duplicated to all children (recursively) when imported */
	DATASMITHFACADE_API void SetPropagateToChildren(bool bPropagate);

	/** Gets whether this animation will be duplicated to all children (recursively) when imported */
	DATASMITHFACADE_API bool GetPropagateToChildren() const;

#ifdef SWIG_FACADE
protected:
#endif

	DATASMITHFACADE_API explicit FDatasmithFacadeVisibilityAnimation(
		const TSharedRef<IDatasmithVisibilityAnimationElement>& InInternalAnimation
	);

	DATASMITHFACADE_API TSharedRef<IDatasmithVisibilityAnimationElement> GetDatasmithVisibilityAnimation() const;
};

class FDatasmithFacadeLevelSequence;

class FDatasmithFacadeSubsequenceAnimation : public FDatasmithFacadeBaseAnimation
{
public:
	DATASMITHFACADE_API FDatasmithFacadeSubsequenceAnimation(const TCHAR* InName);

	/** Get the frame where the subsequence starts */
	DATASMITHFACADE_API int32 GetStartTime() const;

	/** Set the frame where the subsequence starts */
	DATASMITHFACADE_API void SetStartTime(int32 InFrameNumber);

	/** Get the subsequence duration in number of frames */
	DATASMITHFACADE_API int32 GetDuration() const;

	/** Set the subsequence duration in number of frames */
	DATASMITHFACADE_API void SetDuration(int32 InDuration);

	/** Get the time scale used for the subsequence */
	DATASMITHFACADE_API float GetTimeScale() const;

	/** Set the time scale used for the subsequence */
	DATASMITHFACADE_API void SetTimeScale(float InTimeScale);

	/** Get a pointer to the subsequence that this element references */
	DATASMITHFACADE_API FDatasmithFacadeLevelSequence* GetNewSubsequence() const;

	/** Set the subsequence that this element references */
	DATASMITHFACADE_API void SetSubsequence(FDatasmithFacadeLevelSequence* InSubsequence);

#ifdef SWIG_FACADE
protected:
#endif

	DATASMITHFACADE_API explicit FDatasmithFacadeSubsequenceAnimation(
		const TSharedRef<IDatasmithSubsequenceAnimationElement>& InInternalAnimation
	);

	DATASMITHFACADE_API TSharedRef<IDatasmithSubsequenceAnimationElement> GetDatasmithSubsequenceAnimation() const;
};

class FDatasmithFacadeLevelSequence : public FDatasmithFacadeElement
{
public:
	DATASMITHFACADE_API FDatasmithFacadeLevelSequence(const TCHAR* InName);

	/** Get the output filename, it can be absolute or relative to the scene file */
	DATASMITHFACADE_API const TCHAR* GetFile() const;

	/** Set the output filename, it can be absolute or relative to the scene file */
	DATASMITHFACADE_API void SetFile(const TCHAR* InFile);

	/** Return a MD5 hash of the content of the Level Sequence Element. Used in CalculateElementHash to quickly identify Element with identical content */
	DATASMITHFACADE_API void GetFileHash(TCHAR OutBuffer[33], size_t BufferSize) const;

	/** Set the MD5 hash of the Level Sequence file. This should be a hash of its content. */
	DATASMITHFACADE_API void SetFileHash(const TCHAR* Hash);

	/* Gets the frame rate for the animations in the level sequence */
	DATASMITHFACADE_API float GetFrameRate() const;

	/* Sets the frame rate for the animations in the level sequence */
	DATASMITHFACADE_API void SetFrameRate(float FramePerSecs);

	/**
	 * Adds an animation to the level sequence.
	 *
	 * @param InAnimation the animation to add
	 */
	DATASMITHFACADE_API void AddAnimation(FDatasmithFacadeTransformAnimation* InAnimation);

	/** Returns the number of animations in the level sequence */
	DATASMITHFACADE_API int32 GetAnimationsCount() const;

	/** Returns the animation using this index */
	DATASMITHFACADE_API FDatasmithFacadeTransformAnimation* GetNewTransformAnimation(int32 InIndex);
	DATASMITHFACADE_API FDatasmithFacadeVisibilityAnimation* GetNewVisibilityAnimation(int32 InIndex);
	DATASMITHFACADE_API FDatasmithFacadeSubsequenceAnimation* GetNewSubsequenceAnimation(int32 InIndex);

	/**
	 * Removes an animation from the level sequence.
	 *
	 * @param InAnimation the animation to remove
	 */
	DATASMITHFACADE_API void RemoveAnimation(FDatasmithFacadeBaseAnimation* InAnimation);

#ifdef SWIG_FACADE
protected:
#endif

	DATASMITHFACADE_API explicit FDatasmithFacadeLevelSequence(
		const TSharedRef<IDatasmithLevelSequenceElement>& InInternalLevelSequence
	);

	DATASMITHFACADE_API TSharedRef<IDatasmithLevelSequenceElement> GetDatasmithLevelSequence() const;
};

