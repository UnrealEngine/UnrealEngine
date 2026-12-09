// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Component.h"
#include "SpatialMath/Transform.h"
#include "TransformEntityComponent.h"
#include "UObject/SparseDelegate.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "SceneGraph.KeyframedMovement.cubic_bezier_easing_function.gen.h"
#include "SceneGraph.KeyframedMovement.cubic_bezier_easing_function_native.gen.h"
#include "SceneGraph.KeyframedMovement.ease_cubic_bezier_easing_function.gen.h"
#include "SceneGraph.KeyframedMovement.ease_in_cubic_bezier_easing_function.gen.h"
#include "SceneGraph.KeyframedMovement.ease_in_out_cubic_bezier_easing_function.gen.h"
#include "SceneGraph.KeyframedMovement.ease_out_cubic_bezier_easing_function.gen.h"
#include "SceneGraph.KeyframedMovement.easing_function.gen.h"
#include "SceneGraph.KeyframedMovement.keyframed_movement_command_data.gen.h"
#include "SceneGraph.KeyframedMovement.keyframed_movement_component.gen.h"
#include "SceneGraph.KeyframedMovement.keyframed_movement_delta.gen.h"
#include "SceneGraph.KeyframedMovement.keyframed_movement_delta_native.gen.h"
#include "SceneGraph.KeyframedMovement.keyframed_movement_net_command.gen.h"
#include "SceneGraph.KeyframedMovement.keyframed_movement_playback_mode.gen.h"
#include "SceneGraph.KeyframedMovement.keyframed_movement_playback_mode_native.gen.h"
#include "SceneGraph.KeyframedMovement.linear_easing_function.gen.h"
#include "SceneGraph.KeyframedMovement.loop_keyframed_movement_playback_mode.gen.h"
#include "SceneGraph.KeyframedMovement.oneshot_keyframed_movement_playback_mode.gen.h"
#include "SceneGraph.KeyframedMovement.pingpong_keyframed_movement_playback_mode.gen.h"


/*
 * Note on the "_native" structs present in Keyframed Movement Component:
 * 
 * Currently we perform all replication using structs, which are analogous to the classes the verse users
 * will be supplying to our functions as parameters. There are optimization advantages to operating on the
 * structs directly, and having clients avoid mass-allocating verse classes. Once we have client-side verse,
 * and/or convenient runtime verse object replication, we can then move a lot of the functionality of this
 * class into the subclasses (such as encoding playback behavior into the playback_mode subclass). Currently,
 * there is very little to gain by making this struct->class transition until we are ready to open up 
 * subclassing to users and have a way to run client-side user code.
 */

class IExecutionPhase;
namespace verse { class listenable; }

namespace verse {

class keyframed_movement_playback_mode : public UObject
{
	KEYFRAMED_MOVEMENT_PLAYBACK_MODE_DEF()

public:

	/** @return the native representation of this playback mode class. */
	virtual Ekeyframed_movement_playback_mode_native CreateNativePlaybackMode() const
	{
		unimplemented();
		return Ekeyframed_movement_playback_mode_native::OneShot;
	}
};

class oneshot_keyframed_movement_playback_mode : public keyframed_movement_playback_mode
{
	ONESHOT_KEYFRAMED_MOVEMENT_PLAYBACK_MODE_DEF()

public:
	virtual Ekeyframed_movement_playback_mode_native CreateNativePlaybackMode() const override
	{
		return Ekeyframed_movement_playback_mode_native::OneShot;
	}
};

class loop_keyframed_movement_playback_mode : public keyframed_movement_playback_mode
{
	LOOP_KEYFRAMED_MOVEMENT_PLAYBACK_MODE_DEF()

public:
	virtual Ekeyframed_movement_playback_mode_native CreateNativePlaybackMode() const override
	{
		return Ekeyframed_movement_playback_mode_native::Loop;
	}
};

class pingpong_keyframed_movement_playback_mode : public keyframed_movement_playback_mode
{
	PINGPONG_KEYFRAMED_MOVEMENT_PLAYBACK_MODE_DEF()

public:
	virtual Ekeyframed_movement_playback_mode_native CreateNativePlaybackMode() const override
	{
		return Ekeyframed_movement_playback_mode_native::PingPong;
	}
};

class easing_function : public UObject
{
	EASING_FUNCTION_DEF()

public:
	virtual double Evaluate(double Input);
	virtual cubic_bezier_easing_function_native CreateNativeEasing() const;
};

class cubic_bezier_easing_function : public easing_function
{
	CUBIC_BEZIER_EASING_FUNCTION_DEF()

public:
	virtual cubic_bezier_easing_function_native CreateNativeEasing() const override;
	virtual double Evaluate(double Input) override;

	TVal<double> X0;
	TVal<double> Y0;
	TVal<double> X1;
	TVal<double> Y1;
};

class linear_easing_function : public cubic_bezier_easing_function
{
	LINEAR_EASING_FUNCTION_DEF()
};

class ease_cubic_bezier_easing_function : public cubic_bezier_easing_function
{
	EASE_CUBIC_BEZIER_EASING_FUNCTION_DEF()
};

class ease_in_cubic_bezier_easing_function : public cubic_bezier_easing_function
{
	EASE_IN_CUBIC_BEZIER_EASING_FUNCTION_DEF()
};

class ease_out_cubic_bezier_easing_function : public cubic_bezier_easing_function
{
	EASE_OUT_CUBIC_BEZIER_EASING_FUNCTION_DEF()
};

class ease_in_out_cubic_bezier_easing_function : public cubic_bezier_easing_function
{
	EASE_IN_OUT_CUBIC_BEZIER_EASING_FUNCTION_DEF()
};

class keyframed_movement_delta : public UObject
{
	KEYFRAMED_MOVEMENT_DELTA_DEF()

public:
	virtual keyframed_movement_delta_native CreateNativeKeyframe() const;

	TVal<FVTransform> Transform = FVTransform{ .Scale = FVVector3{ 0.0, 0.0, 0.0 } };
	TVal<double> Duration;
	TVal<TNonNullPtr<easing_function>> Easing{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
};

struct cubic_bezier_easing_function_native
{
	CUBIC_BEZIER_EASING_FUNCTION_NATIVE_BODY()

	double X0 = 0.0;
	double Y0 = 0.0;
	double X1 = 1.0;
	double Y1 = 1.0;

	double Evaluate(const double Input) const;
};

struct keyframed_movement_delta_native
{
	KEYFRAMED_MOVEMENT_DELTA_NATIVE_BODY()

public:
	FVTransform Transform = FVTransform{ .Scale = FVVector3{ 0.0, 0.0, 0.0 } };
	double Duration;
	cubic_bezier_easing_function_native Easing;
};

struct keyframed_movement_command_data
{
	KEYFRAMED_MOVEMENT_COMMAND_DATA_BODY()

public:
	Ekeyframed_movement_net_command Command{};
	double CommandServerTime;
	double StartTimeForPlay;
	TOptional<double> ServerStartTimeForBlendOut;
	double BlendOutDuration;
	FVTransform HaltTransform;
	TArray<verse::keyframed_movement_delta_native> Keyframes;
	Ekeyframed_movement_playback_mode_native PlaybackMode;
	
	void SetHaltCommand(const double ServerTimeIn, const FVTransform& HaltTransformIn)
	{
		Command = Ekeyframed_movement_net_command::HaltAt;
		CommandServerTime = ServerTimeIn;
		HaltTransform = HaltTransformIn;
	}

	void SetPlayCommand(const double ServerTimeIn, const double StartTimeIn, const TArray<keyframed_movement_delta_native>& KeyframesIn, const Ekeyframed_movement_playback_mode_native PlaybackModeIn)
	{
		Command = Ekeyframed_movement_net_command::PlayFrom;
		CommandServerTime = ServerTimeIn;
		ServerStartTimeForBlendOut.Reset();
		StartTimeForPlay = StartTimeIn;
		Keyframes = KeyframesIn;
		PlaybackMode = PlaybackModeIn;
	}

	void SetBlendOutCommand(const double ServerTimeIn, const double BlendOutDurationIn)
	{
		Command = Ekeyframed_movement_net_command::PlayFrom;
		ServerStartTimeForBlendOut = ServerTimeIn;
		BlendOutDuration = BlendOutDurationIn;
	}
};

class keyframed_movement_component : public component
{
	KEYFRAMED_MOVEMENT_COMPONENT_DEF()

public:

	// Verse API.
	COMPONENT_API void Play();
	COMPONENT_API void Stop(double BlendOutTime);
	COMPONENT_API void Pause();

	COMPONENT_API void SetKeyframes(TArray<TNonNullPtr<keyframed_movement_delta>> const& RelativeKeyframes, TNonNullPtr<verse::keyframed_movement_playback_mode> PlaybackMode);

	COMPONENT_API TOptional<EVerseTrue> IsPlaying();
	COMPONENT_API TOptional<EVerseTrue> IsPaused();
	COMPONENT_API TOptional<EVerseTrue> HasValidAnimation();

	// component interface
	COMPONENT_API virtual void OnInitializedInternal() override;
	COMPONENT_API virtual void OnBeginSimulationInternal() override;
	COMPONENT_API virtual void OnEndSimulationInternal() override;
	// End Verse API

	/** Triggered when a keyframe is reached. (int64 KeyFrame, bool bIsReversed) */
	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnKeyframedMovementKeyframeReachedSignatureNative, int64, bool);
	FOnKeyframedMovementKeyframeReachedSignatureNative OnKeyframedMovementKeyframeReachedNativeDelegate;

	/** Triggered when the scheduled movement is completed. */
	DECLARE_MULTICAST_DELEGATE(FOnKeyframedMovementCompleteSignatureNative);
	FOnKeyframedMovementCompleteSignatureNative OnKeyframedMovementCompleteNativeDelegate;

private:

	struct FKeyframeBoundaries
	{
		int32 FromIndex = 0;
		int32 ToIndex = 1;
		bool operator==(const FKeyframeBoundaries& Rhs) const { return FromIndex == Rhs.FromIndex && ToIndex == Rhs.ToIndex; }
		bool operator!=(const FKeyframeBoundaries& Rhs) const { return !(*this == Rhs); }
	};

	/** Data unique to the clients. */
	struct FKeyframedMovementClientData
	{
		TArray<keyframed_movement_command_data> CommandQueue{};
		FVTransform LastGoodInitialTransform{};
		double InferredAnimationServerStartTime = 0.0;
		double LastProcessedCommandServerTime = -1.0;

		uint8 bReceivedCommand : 1 = 0;
		uint8 bLastGoodInitialDataValid : 1 = 0;
	};

	struct FKeyframeIndexAndDirection
	{
		int32 Index = INDEX_NONE;
		bool bInReverse = false;
	};

	void PostRepNotifies() override;
	COMPONENT_API void OnRep__PendingCommand();

	void SetAnimationTickEnabled(const bool bAnimationEnabled);
	bool HasAuthority() const;
	void SetPlaying(const bool bInPlaying);
	void BlendOutInternal(const double BlendOutDuration);
	void StopInternal(const bool bNotifyListenersOfStateChange);
	bool SetKeyframesInternal(TArray<TNonNullPtr<keyframed_movement_delta>> const& RelativeKeyframes, Ekeyframed_movement_playback_mode_native PlaybackModeIn, bool NotifyStateChangeListeners);
	void ClientProcessSingleCommand(const keyframed_movement_command_data& Command, double CurrentTime);
	void ClientProcessCommandQueue();
	void OnPrePhysics(float DeltaTime);
	double GetServerWorldTimeSeconds() const;
	void SeekTo(FKeyframeIndexAndDirection& LastState, double SeekAheadTime, FKeyframeIndexAndDirection& OutCurrentState, double& OutElapsedTimeInCurrentState);
	void SeekTo(FKeyframeBoundaries& OutKeyframeBoundaries, double AnimationTimestamp, double& OutTimeInKeyframe);
	FKeyframeIndexAndDirection GetNextKeyframeIndexAndDirection(const FKeyframeIndexAndDirection& CurrentKeyframe);
	void InterpolateAndApply(const FKeyframeBoundaries CurrentBoundaries, const double ElapsedTimeInKeyframe);
	IExecutionPhase* GetAnimationTickExecutionPhase() const;

	void NotifyKeyframeReached(const int64 LastKeyframePassed, const bool bWasInReverse);
	void NotifyMovementComplete();
	void NotifyStopped();
	void NotifyPlayed();
	void NotifyPaused();

	FVTransform GetContextualTransform() const;
	void SetContextualTransform(const FVTransform& Transform);

	TVal<TInterfaceInstance<verse::listenable>> KeyframeReachedEvent{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };

	TVal<TInterfaceInstance<verse::listenable>> StoppedEvent{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
	TVal<TInterfaceInstance<verse::listenable>> PlayedEvent{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
	TVal<TInterfaceInstance<verse::listenable>> PausedEvent{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
	TVal<TInterfaceInstance<verse::listenable>> FinishedEvent{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
	TPtr<TOptional<double>> Duration;

	TWeakObjectPtr<transform_component> Target = nullptr;

	TPtr<keyframed_movement_command_data> _PendingCommand;
	FKeyframedMovementClientData ClientData;

	TArray<keyframed_movement_delta_native> Keyframes;
	Ekeyframed_movement_playback_mode_native PlaybackMode = Ekeyframed_movement_playback_mode_native::OneShot;
	double SingleDirectionAnimationDuration = 0.0;
	bool bPlaying = false;
	bool bBlendOutCompleted = false;
	double CurrentAnimationTimestamp = 0.0;
	FKeyframeBoundaries LastFrameKeyframeBoundaries = { 0, 1 };

	FUpdateConnector AnimationTickConnector;

	// Target's <predicts> transform access policies from before this component applied its own, restored when it stops simulating.
	UE::EPredictsTransformAccessPolicy SavedPredictsTransformReadPolicy = UE::EPredictsTransformAccessPolicy::Default;
	UE::EPredictsTransformAccessPolicy SavedPredictsTransformWritePolicy = UE::EPredictsTransformAccessPolicy::Default;
};

} // verse

