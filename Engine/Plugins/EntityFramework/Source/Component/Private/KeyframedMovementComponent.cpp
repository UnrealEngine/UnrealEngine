// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "KeyframedMovementComponent.h"

#include "Curves/CurveEvaluation.h"
#include "Entity.h"
#include "ExecutionEngine.h"
#include "ExecutionManager.h"
#include "ExecutionPhase.h"
#include "GameFramework/GameStateBase.h"
#include "HAL/IConsoleManager.h"
#include "Net/UnrealNetwork.h"
#include "ReplicationEntityComponent.h"
#include "VerseEvent.h"
#include "VerseString.h"

#include "SceneGraph.KeyframedMovement.cubic_bezier_easing_function.gen.ipp"
#include "SceneGraph.KeyframedMovement.cubic_bezier_easing_function_native.gen.ipp"
#include "SceneGraph.KeyframedMovement.ease_cubic_bezier_easing_function.gen.ipp"
#include "SceneGraph.KeyframedMovement.ease_in_cubic_bezier_easing_function.gen.ipp"
#include "SceneGraph.KeyframedMovement.ease_in_out_cubic_bezier_easing_function.gen.ipp"
#include "SceneGraph.KeyframedMovement.ease_out_cubic_bezier_easing_function.gen.ipp"
#include "SceneGraph.KeyframedMovement.easing_function.gen.ipp"
#include "SceneGraph.KeyframedMovement.keyframed_movement_command_data.gen.ipp"
#include "SceneGraph.KeyframedMovement.keyframed_movement_component.gen.ipp"
#include "SceneGraph.KeyframedMovement.keyframed_movement_delta.gen.ipp"
#include "SceneGraph.KeyframedMovement.keyframed_movement_delta_native.gen.ipp"
#include "SceneGraph.KeyframedMovement.keyframed_movement_net_command.gen.ipp"
#include "SceneGraph.KeyframedMovement.keyframed_movement_playback_mode.gen.ipp"
#include "SceneGraph.KeyframedMovement.keyframed_movement_playback_mode_native.gen.ipp"
#include "SceneGraph.KeyframedMovement.linear_easing_function.gen.ipp"
#include "SceneGraph.KeyframedMovement.loop_keyframed_movement_playback_mode.gen.ipp"
#include "SceneGraph.KeyframedMovement.oneshot_keyframed_movement_playback_mode.gen.ipp"
#include "SceneGraph.KeyframedMovement.pingpong_keyframed_movement_playback_mode.gen.ipp"


DECLARE_STATS_GROUP(TEXT("Verse Keyframed Movement Component"), STATGROUP_VerseKeyframedMovementComponent, STATCAT_Advanced);
DECLARE_CYCLE_STAT(TEXT("Verse keyframed_movement_component KeyframeReachedCallback"), STAT_keyframed_movement_component_KeyframeReachedCallback, STATGROUP_VerseKeyframedMovementComponent);
DECLARE_CYCLE_STAT(TEXT("Verse keyframed_movement_component MovementCompleteCallback"), STAT_keyframed_movement_component_MovementCompleteCallback, STATGROUP_VerseKeyframedMovementComponent);

DEFINE_LOG_CATEGORY_STATIC(LogKeyframedMovement, Log, All);

namespace KeyframedMovementComponent
{
	static bool bIgnoreInitialStateHaltTransform = true;
	static FAutoConsoleVariableRef CVarIgnoreInitialStateHaltTransform(
		TEXT("SceneGraph.KeyframedMovement.IgnoreInitialStateHaltTransform"),
		bIgnoreInitialStateHaltTransform,
		TEXT("If true, a HaltAt command received with a client instance's initial replicated state does not overwrite the replicated LocalTransform."),
		ECVF_Default);

	static bool bIgnoreInitialStateFinishedPlayTransform = true;
	static FAutoConsoleVariableRef CVarIgnoreInitialStateFinishedPlayTransform(
		TEXT("SceneGraph.KeyframedMovement.IgnoreInitialStateFinishedPlayTransform"),
		bIgnoreInitialStateFinishedPlayTransform,
		TEXT("If true, a PlayFrom command for an already finished animation received with a client instance's initial replicated state does not overwrite the replicated LocalTransform."),
		ECVF_Default);

	static bool bResumeAnimationTickOnBeginSimulation = true;
	static FAutoConsoleVariableRef CVarResumeAnimationTickOnBeginSimulation(
		TEXT("SceneGraph.KeyframedMovement.ResumeAnimationTickOnBeginSimulation"),
		bResumeAnimationTickOnBeginSimulation,
		TEXT("If true, a component that is playing or holds queued client commands re-registers its animation tick when its entity begins simulation again."),
		ECVF_Default);

	static int32 GPredictsTransformReadPolicy = 4;
	static FAutoConsoleVariableRef CVarPredictsTransformReadPolicy(TEXT("SceneGraph.Predicts.KeyframedMovementTransformRead"), GPredictsTransformReadPolicy,
		TEXT("What a client <predicts> read of a transform driven by a keyframed movement component does: 0 proceeds, 1 proceeds with a warning, 2 reads as the identity transform with a warning, 3 aborts the client prediction, 4 raises a Verse runtime error. Applies to components that begin simulating after a change."),
		ECVF_Default);

	static int32 GPredictsTransformWritePolicy = 4;
	static FAutoConsoleVariableRef CVarPredictsTransformWritePolicy(TEXT("SceneGraph.Predicts.KeyframedMovementTransformWrite"), GPredictsTransformWritePolicy,
		TEXT("What a client <predicts> write to a transform driven by a keyframed movement component does: 0 proceeds, 1 proceeds with a warning, 2 skips with a warning, 3 skips and aborts the client prediction, 4 skips with a Verse runtime error. Applies to components that begin simulating after a change."),
		ECVF_Default);

	// The fixed selectors from Proceed on line up with the cvars' 0 to 4 scale.
	static UE::EPredictsTransformAccessPolicy PredictsTransformAccessPolicy(int32 CVarValue)
	{
		static_assert(static_cast<int32>(UE::EPredictsTransformAccessPolicy::RuntimeError) - static_cast<int32>(UE::EPredictsTransformAccessPolicy::Proceed) == 4);
		return static_cast<UE::EPredictsTransformAccessPolicy>(static_cast<int32>(UE::EPredictsTransformAccessPolicy::Proceed) + FMath::Clamp(CVarValue, 0, 4));
	}

	/**
	 * Interpolate transforms by individual field.
	 * This preserves the behavior from FortKeyframedMovementComponent.
	 */
	static FTransform InterpolateTransform(const FTransform& A, const FTransform& B, const double Alpha)
	{
		FTransform Result;
		Result.SetRotation(FQuat::Slerp(A.GetRotation(), B.GetRotation(), Alpha));
		Result.SetLocation(FMath::Lerp<FVector>(A.GetLocation(), B.GetLocation(), Alpha));
		Result.SetScale3D(FMath::Lerp<FVector>(A.GetScale3D(), B.GetScale3D(), Alpha));
		return Result;
	}

	static FVTransform InterpolateTransform(const FVTransform& A, const FVTransform& B, const double Alpha)
	{
		const FTransform Result = InterpolateTransform(VerseSpatialMath::GetFTransform(A),
													   VerseSpatialMath::GetFTransform(B),
													   Alpha);
		return VerseSpatialMath::CreateFromFTransform(Result);
	}

	/**
	 * Add transforms together field-wise to form a combined pose.
	 */
	static FVTransform ComposeTransforms(const FVTransform& Lhs, const FVTransform& Rhs)
	{
		const FTransform LhsNative = VerseSpatialMath::GetFTransform(Lhs);
		const FTransform RhsNative = VerseSpatialMath::GetFTransform(Rhs);

		FTransform Result;
		Result.SetTranslation(LhsNative.GetTranslation() + RhsNative.GetTranslation());
		Result.SetRotation(LhsNative.GetRotation() * RhsNative.GetRotation());
		Result.SetScale3D(LhsNative.GetScale3D() + RhsNative.GetScale3D());
		return VerseSpatialMath::CreateFromFTransform(Result);
	}

	/**
	 * Create a transform that maps from one pose to another.
	 */
	static FVTransform FromToTransform(const FVTransform& From, const FVTransform& To)
	{
		const FTransform ToNative = VerseSpatialMath::GetFTransform(To);
		const FTransform FromNative = VerseSpatialMath::GetFTransform(From);

		FTransform Result = FTransform::Identity;
		Result.SetTranslation(ToNative.GetTranslation() - FromNative.GetTranslation());
		Result.SetRotation(ToNative.GetRotation() * FromNative.GetRotation().Inverse());
		Result.SetScale3D(ToNative.GetScale3D() - FromNative.GetScale3D());

		return VerseSpatialMath::CreateFromFTransform(Result);
	}

	static double CalculateDuration(const TArray<verse::keyframed_movement_delta_native>& Frames)
	{
		double Duration = 0.0;
		for (const auto& Frame : Frames)
		{
			Duration += Frame.Duration;
		}
		return Duration;
	}
}

namespace verse {
namespace KeyframedMovement {

	/** Check if bezier parameters are within the valid range. */
	static bool ValidateCubicBezier(const double X0, const double X1)
	{
		return (X0 >= 0.0) && (X1 >= 0.0) && (X0 <= 1.0) && (X1 <= 1.0);
	}

	/**
	 * Uses Newton-Raphson iteration to find the root of a cubic polynomial given 
	 * the constraint that the polynomial be monotonic with exactly one root on [0,1]
	 * The input coefficients are in the order (1 t^2 t^3 t^4)
	 */
	static double FindRootOfConstrainedCubicBezier(const TStaticArray<double, 4>& Coeffs, const double Guess)
	{
		ensureMsgf(Guess <= 1.0 && 0.0 <= Guess, TEXT("Invalid initial guess provided for the root of the cubic polynomial. Guess was %f"), Guess);
		const TStaticArray<double, 3> DerivativeCoeffs = { Coeffs[1], 2 * Coeffs[2], 3 * Coeffs[3] };
		const int MaxIters = 10;
		double Improvement = 1.0;
		double Root = Guess;
		for (int Iter = 0; Iter < MaxIters && FMath::Abs(Improvement) > UE_KINDA_SMALL_NUMBER; Iter++)
		{
			const double Numerator = ((Coeffs[3] * Root + Coeffs[2]) * Root + Coeffs[1]) * Root + Coeffs[0];
			const double Denominator = (DerivativeCoeffs[2] * Root + DerivativeCoeffs[1]) * Root + DerivativeCoeffs[0];
			const double NewRoot = FMath::Clamp(Root - Numerator / Denominator, 0.0, 1.0);

			Improvement = NewRoot - Root;
			Root = NewRoot;
		}
		return Root;
	}

	static double CalculateInterpolationParameterCubicBezier(const double T, const double X0, const double Y0, const double X1, const double Y1)
	{
		if (X0 != Y0 || X1 != Y1)
		{
			// Original reference code: UFortKeyframedMovementComponent::CalculateInterpolationParameter
			// Not a trivial linear interpolation, so let's do the math
			// We need to find the Y coordinate of the curve for a X=T (per https://www.w3.org/TR/css-easing-1/)
			// First convert the X1, Y1, X2, Y2 style parameters to power basis (t^3 t^2 t 1). We are only interested in 
			// the X portion at this point since we are just solving X(t) = T = At^3 + Bt^2 + Ct + D (for some A, B, C, D which will 
			// be computed and stored in Coeffs). The curve is actually defined via 4 points but the first and last are implicitly 0 and 1
			// for easing case
			// Note that we swap the order of the roots in the array to make things a little nicer. So Coeffs[3] is the third order coefficient.

			TStaticArray<double, 4> Coeffs;
			UE::Curves::BezierToPower(0.0, X0, X1, 1.0, &Coeffs[3], &Coeffs[2], &Coeffs[1], &Coeffs[0]);
			// Our solver finds the roots of the equation, so convert from T = At^3 + Bt^2 + Ct + D to 0 = ... + (D - T)
			Coeffs[0] = Coeffs[0] - T;

			const double Root = FindRootOfConstrainedCubicBezier(Coeffs, T);

			// Now that we know the value of t for which X(t) = T, calculate Y(t). This is our new blend weight/interpolation parameter
			return UE::Curves::BezierInterp(0.0, Y0, Y1, 1.0, Root);
		}

		return T;
	}

	static double EvaluateCubicBezier(const double T, const double X0, const double Y0, const double X1, const double Y1)
	{
		if (ValidateCubicBezier(X0, X1))
		{
			return CalculateInterpolationParameterCubicBezier(T, X0, Y0, X1, Y1);
		}

		return T;
	}
}// KeyframedMovementComponent

KEYFRAMED_MOVEMENT_DELTA_IMPL()

EASING_FUNCTION_IMPL()
CUBIC_BEZIER_EASING_FUNCTION_IMPL()
LINEAR_EASING_FUNCTION_IMPL()
EASE_CUBIC_BEZIER_EASING_FUNCTION_IMPL()
EASE_IN_CUBIC_BEZIER_EASING_FUNCTION_IMPL()
EASE_OUT_CUBIC_BEZIER_EASING_FUNCTION_IMPL()
EASE_IN_OUT_CUBIC_BEZIER_EASING_FUNCTION_IMPL()

KEYFRAMED_MOVEMENT_PLAYBACK_MODE_IMPL()
ONESHOT_KEYFRAMED_MOVEMENT_PLAYBACK_MODE_IMPL()
LOOP_KEYFRAMED_MOVEMENT_PLAYBACK_MODE_IMPL()
PINGPONG_KEYFRAMED_MOVEMENT_PLAYBACK_MODE_IMPL()

cubic_bezier_easing_function_native easing_function::CreateNativeEasing() const
{
	return cubic_bezier_easing_function_native{ 0.0, 0.0, 1.0, 1.0 }; // Linear
}

cubic_bezier_easing_function_native cubic_bezier_easing_function::CreateNativeEasing() const
{
	return cubic_bezier_easing_function_native{ X0, Y0, X1, Y1 };
}

double cubic_bezier_easing_function::Evaluate(double Input)
{
	return CreateNativeEasing().Evaluate(Input);
}

double cubic_bezier_easing_function_native::Evaluate(const double Input) const
{
	// It's part of the API contract that we never pass in Input outside of the range [0, 1]
	return KeyframedMovement::EvaluateCubicBezier(FMath::Clamp(Input, 0.0, 1.0), X0, Y0, X1, Y1);
}

keyframed_movement_delta_native keyframed_movement_delta::CreateNativeKeyframe() const
{
	keyframed_movement_delta_native Keyframe;
	Keyframe.Transform = Transform.Get();
	Keyframe.Duration = Duration.Get();
	Keyframe.Easing = Easing->CreateNativeEasing();
	return Keyframe;
}

double easing_function::Evaluate(double Input)
{
	unimplemented();
	return Input;
}

} // Verse

namespace verse {

// ----------------------------------------------------------------
// transform_component
// ----------------------------------------------------------------
KEYFRAMED_MOVEMENT_COMPONENT_IMPL();

void keyframed_movement_component::OnInitializedInternal()
{
	Super::OnInitializedInternal();

	Target = UE::SceneGraphAPI::GetOrCreateComponentByType<transform_component>(Entity);
	checkf(Target.IsValid(), TEXT("This camera component is expecting a transform component"));
}

void keyframed_movement_component::OnBeginSimulationInternal()
{
	Super::OnBeginSimulationInternal();

	if (transform_component* Transform = Target.Get())
	{
		Transform->GetPredictsTransformAccessPolicies(SavedPredictsTransformReadPolicy, SavedPredictsTransformWritePolicy);
		Transform->SetPredictsTransformAccessPolicies(KeyframedMovementComponent::PredictsTransformAccessPolicy(KeyframedMovementComponent::GPredictsTransformReadPolicy),
			KeyframedMovementComponent::PredictsTransformAccessPolicy(KeyframedMovementComponent::GPredictsTransformWritePolicy));
	}

	if (KeyframedMovementComponent::bResumeAnimationTickOnBeginSimulation)
	{
		// The animation tick is released at EndSimulation; resume it from the state that survived if readded to the simulation.
		SetAnimationTickEnabled(bPlaying || !ClientData.CommandQueue.IsEmpty());
	}
}

void keyframed_movement_component::OnEndSimulationInternal()
{
	SetAnimationTickEnabled(false);

	if (transform_component* Transform = Target.Get())
	{
		Transform->SetPredictsTransformAccessPolicies(SavedPredictsTransformReadPolicy, SavedPredictsTransformWritePolicy);
	}

	Super::OnEndSimulationInternal();
}

void keyframed_movement_component::Pause()
{
#if WITH_SERVER_CODE
	if (HasAuthority() && Target.IsValid() && bPlaying)
	{
		keyframed_movement_command_data NewPendingCommand = _PendingCommand.Get();
		NewPendingCommand.SetHaltCommand(GetServerWorldTimeSeconds(), GetContextualTransform());
		_PendingCommand.Set(NewPendingCommand, this);

		NotifyPaused();

		SetPlaying(false);
	}
#endif // WITH_SERVER_CODE
}

void keyframed_movement_component::Stop(double BlendOutTime)
{
#if WITH_SERVER_CODE
	BlendOutInternal(BlendOutTime);
#endif // WITH_SERVER_CODE
}

void keyframed_movement_component::Play()
{
#if WITH_SERVER_CODE
	if (!bPlaying && HasAuthority())
	{
		if (!HasValidAnimation())
		{
			return;
		}

		SetPlaying(true);
		NotifyPlayed();

		if (CurrentAnimationTimestamp == 0.0)
		{
			LastFrameKeyframeBoundaries = FKeyframeBoundaries{ 0, 1 };
		}

		keyframed_movement_command_data NewPendingCommand = _PendingCommand.Get();
		NewPendingCommand.SetPlayCommand(GetServerWorldTimeSeconds(), CurrentAnimationTimestamp, Keyframes, PlaybackMode);
		_PendingCommand.Set(NewPendingCommand, this);
	}
#endif // WITH_SERVER_CODE
}

void keyframed_movement_component::SetKeyframes(TArray<TNonNullPtr<keyframed_movement_delta>> const& RelativeKeyframes, TNonNullPtr<verse::keyframed_movement_playback_mode> PlaybackModeIn)
{
#if WITH_SERVER_CODE
	constexpr bool NotifyStateChangeListeners = true;
	SetKeyframesInternal(RelativeKeyframes, PlaybackModeIn->CreateNativePlaybackMode(), NotifyStateChangeListeners);
#endif // WITH_SERVER_CODE
}

bool keyframed_movement_component::SetKeyframesInternal(TArray<TNonNullPtr<keyframed_movement_delta>> const& RelativeKeyframes, Ekeyframed_movement_playback_mode_native PlaybackModeIn, bool NotifyStateChangeListeners)
{
	const bool bWasPlaying = bPlaying;

	// Server
	StopInternal(false);

	if (RelativeKeyframes.IsEmpty())
	{
		return false;
	}

	// Our stored keyframes are "fence posts" whereas the inputs are the "gaps" (deltas), so we store one more.
	// The time value stored in Keyframe[X] is the time to move from Keyframe[X-1] to Keyframe[X]. It is 0 for the first keyframe

	Keyframes.Reset(RelativeKeyframes.Num() + 1);

	// Set the first frame to the initial pose
	{
		keyframed_movement_delta_native InitialFrame;

		// First keyframe is the current pose
		InitialFrame.Transform = GetContextualTransform();
		InitialFrame.Duration = 0.0;

		Keyframes.Add(InitialFrame);
	}

	// Copy all the existing keyframes
	for (const TNonNullPtr<keyframed_movement_delta>& RelativeKeyFrame : RelativeKeyframes)
	{
		keyframed_movement_delta_native& NativeKeyframe = Keyframes.Add_GetRef(RelativeKeyFrame->CreateNativeKeyframe());

		// Verse code can bypass Duration's editor MinValue. Clamp to 0.0
		if (!(NativeKeyframe.Duration >= 0.0))
		{
			UE_LOGF(LogKeyframedMovement, Warning, "keyframed_movement_component on '%ls': keyframe %d has invalid duration %f, using 0.0 instead.",
				*GetPathName(), Keyframes.Num() - 1, NativeKeyframe.Duration);
			NativeKeyframe.Duration = 0.0;
		}
	}

	// Convert the rest of the relative keyframes [1..N) into absolute keyframes
	SingleDirectionAnimationDuration = 0.0;
	for (int32 KeyframeIdx = 1; KeyframeIdx < Keyframes.Num(); KeyframeIdx++)
	{
		const FVTransform& PreviousAbsoluteTransform = Keyframes[KeyframeIdx - 1].Transform;
		const FVTransform& CurrentDeltaTransform = Keyframes[KeyframeIdx].Transform;
		Keyframes[KeyframeIdx].Transform = KeyframedMovementComponent::ComposeTransforms(PreviousAbsoluteTransform, CurrentDeltaTransform);
		SingleDirectionAnimationDuration += Keyframes[KeyframeIdx].Duration;
	}

	PlaybackMode = PlaybackModeIn;
	
	if (PlaybackMode == Ekeyframed_movement_playback_mode_native::OneShot)
	{
		Duration = SingleDirectionAnimationDuration;
	}
	else
	{
		Duration = TOptional<double>{};
	}

	if (bWasPlaying && NotifyStateChangeListeners)
	{
		NotifyStopped();
	}

	return true;
}

void keyframed_movement_component::ClientProcessSingleCommand(const keyframed_movement_command_data& Command, double CurrentTime)
{
	// Ignore commands that are not later than our last processed command.
	if (Command.CommandServerTime <= ClientData.LastProcessedCommandServerTime)
	{
		return;
	}

	const bool bIsInitialStateCommand = ClientData.LastProcessedCommandServerTime < 0.0;

	switch (Command.Command)
	{
		case Ekeyframed_movement_net_command::HaltAt:
		{
			SetPlaying(false);

			if (!bIsInitialStateCommand || !KeyframedMovementComponent::bIgnoreInitialStateHaltTransform)
			{
				// A final halt command stays cached in this component forever.
				// If this component is ever created on a client at a later point in time - eg from JiP or the entity getting reparented
				// This final halt transform will stomp whatever changes to transform have happened between the halt and the creation on the client
				// Don't apply a halt's transform if this is the first time the client is processing received state
				SetContextualTransform(Command.HaltTransform);
				ClientData.LastGoodInitialTransform = Command.HaltTransform;
				ClientData.bLastGoodInitialDataValid = true;
			}

			break;
		}
		case Ekeyframed_movement_net_command::PlayFrom:
		{
			Keyframes = Command.Keyframes;
			PlaybackMode = Command.PlaybackMode;

			// Regardless of command, recalculate the animation duration if we got a new animation
			SingleDirectionAnimationDuration = KeyframedMovementComponent::CalculateDuration(Keyframes);

			if (Keyframes.Num() > 1)
			{
				const double ElapsedTime = CurrentTime - Command.CommandServerTime;
				CurrentAnimationTimestamp = Command.StartTimeForPlay + ElapsedTime;
				ClientData.InferredAnimationServerStartTime = Command.CommandServerTime - Command.StartTimeForPlay;

				if (Command.StartTimeForPlay == 0.0)
				{
					LastFrameKeyframeBoundaries = FKeyframeBoundaries{ 0, 1 };
				}

				bool AnimationComplete = false;
				if (PlaybackMode == Ekeyframed_movement_playback_mode_native::OneShot && CurrentAnimationTimestamp > SingleDirectionAnimationDuration)
				{
					AnimationComplete = true;
				}

				if (AnimationComplete)
				{
					// A finished animation's PlayFrom stays cached in this component just like a final halt does.
					// Don't apply its last keyframe if this is the first time the client is processing received state
					if (!bIsInitialStateCommand || !KeyframedMovementComponent::bIgnoreInitialStateFinishedPlayTransform)
					{
						SetContextualTransform(Keyframes[Keyframes.Num() - 1].Transform);
					}

					SetPlaying(false);
				}
				else
				{
					SetPlaying(true);
				}

				ClientData.LastGoodInitialTransform = Keyframes[0].Transform;
				ClientData.bLastGoodInitialDataValid = true;
			}
			break;
		}
		default:
		{
			unimplemented();
		}
	}

	ClientData.LastProcessedCommandServerTime = Command.CommandServerTime;
}

void keyframed_movement_component::ClientProcessCommandQueue()
{
	if (ClientData.CommandQueue.Num() > 0)
	{
		const double CurrentTime = GetServerWorldTimeSeconds();

		bool ProcessedAnyCommands = false;
		while (ClientData.CommandQueue.Num() > 0 && ClientData.CommandQueue[0].CommandServerTime <= CurrentTime)
		{
			ClientProcessSingleCommand(ClientData.CommandQueue[0], CurrentTime);
			ClientData.CommandQueue.RemoveAt(0);
			ProcessedAnyCommands = true;
		}

		if (ClientData.CommandQueue.Num() > 0)
		{
			SetAnimationTickEnabled(true);
		}
	}
}

TOptional<EVerseTrue> keyframed_movement_component::IsPlaying()
{
	return bPlaying ? TOptional<EVerseTrue>{EVerseTrue::Value} : TOptional<EVerseTrue>{};
}

TOptional<EVerseTrue> keyframed_movement_component::IsPaused()
{
	return (!bPlaying && CurrentAnimationTimestamp != 0.0 && !bBlendOutCompleted) ? TOptional<EVerseTrue>{EVerseTrue::Value} : TOptional<EVerseTrue>{};
}

TOptional<EVerseTrue> keyframed_movement_component::HasValidAnimation()
{
	return (Keyframes.Num() > 0) ? TOptional<EVerseTrue>{EVerseTrue::Value} : TOptional<EVerseTrue>{};
}

void keyframed_movement_component::OnPrePhysics(float DeltaTime)
{
	// Server and Client

	if (!HasAuthority())
	{
		ClientProcessCommandQueue();
	}

	UWorld* World = GetWorld();
	FKeyframeBoundaries CurrentKeyframeBoundaries;
	bool AnimationNowComplete = false;

	if (World && bPlaying)
	{
		if (HasAuthority())
		{
			CurrentAnimationTimestamp += DeltaTime;
		}
		else
		{
			// Time sync can move the client's server time back to before the play started.
			CurrentAnimationTimestamp = FMath::Max(0.0, GetServerWorldTimeSeconds() - ClientData.InferredAnimationServerStartTime);
		}

		double ScaledCurrentAnimationTimestamp = CurrentAnimationTimestamp;
		if (_PendingCommand.Get().ServerStartTimeForBlendOut.IsSet())
		{
			const double BlendOutStartTimestamp = (_PendingCommand.Get().ServerStartTimeForBlendOut.GetValue() - _PendingCommand.Get().CommandServerTime);
			const double TimeInBlendOut = CurrentAnimationTimestamp - BlendOutStartTimestamp;
			if (TimeInBlendOut > 0.0)
			{
				const double BlendOutDuration = _PendingCommand.Get().BlendOutDuration;
				const double BlendOutAlpha = (BlendOutDuration > 0.0) ? FMath::Min(TimeInBlendOut / BlendOutDuration, 1.0) : 1.0;

				// To "blend out", we are slowing down time within the blendout region. The BlendOutFactor represents how much progress through
				// the interval we will make in the alloted blendout time. The result is then curved to create a pleasing slowdown. Since this
				// animation can "displace", we have to accept that in a blendout we will not cover as much "delta" as we would if the animation
				// finishes playing out. We are forced to operate on time because dampening the "deltas" on each frame will lead to inconsistent
				// displacement when DeltaTime is not perfectly consistent. Frame-independant Lerp might work here if we really need deltas.

				const double BlendOutFactor = 0.5; // [0,..,1]
				const double ScaledTimeInBlendOut = FMath::Lerp(TimeInBlendOut, TimeInBlendOut * BlendOutFactor, BlendOutAlpha);
				ScaledCurrentAnimationTimestamp = BlendOutStartTimestamp + ScaledTimeInBlendOut;

				if (BlendOutAlpha >= 1.0)
				{
					AnimationNowComplete = true;
					bBlendOutCompleted = true;
				}
			}
		}

		if (PlaybackMode == Ekeyframed_movement_playback_mode_native::OneShot && (ScaledCurrentAnimationTimestamp > SingleDirectionAnimationDuration))
		{
			AnimationNowComplete = true;
			if (Keyframes.Num() > 0)
			{
				SetContextualTransform(Keyframes.Last().Transform);
			}
			else if (ClientData.bLastGoodInitialDataValid)
			{
				SetContextualTransform(ClientData.LastGoodInitialTransform);
			}
		}
		else
		{
			double WrappedCurrentAnimationTimestamp = ScaledCurrentAnimationTimestamp;
			const bool bIsRepeatingMode = PlaybackMode == Ekeyframed_movement_playback_mode_native::Loop || PlaybackMode == Ekeyframed_movement_playback_mode_native::PingPong;
			if (bIsRepeatingMode && !(SingleDirectionAnimationDuration > 0.0))
			{
				WrappedCurrentAnimationTimestamp = 0.0;
			}
			else if (PlaybackMode == Ekeyframed_movement_playback_mode_native::Loop)
			{
				WrappedCurrentAnimationTimestamp = fmod(ScaledCurrentAnimationTimestamp, SingleDirectionAnimationDuration);
			}
			else if (PlaybackMode == Ekeyframed_movement_playback_mode_native::PingPong)
			{
				WrappedCurrentAnimationTimestamp = fmod(ScaledCurrentAnimationTimestamp, 2.0 * SingleDirectionAnimationDuration);
			}

			double TimeInCurrentKeyframe = 0.0;
			SeekTo(CurrentKeyframeBoundaries, WrappedCurrentAnimationTimestamp, TimeInCurrentKeyframe);
			InterpolateAndApply(CurrentKeyframeBoundaries, TimeInCurrentKeyframe);
		}
	}

	if (AnimationNowComplete)
	{
		SetPlaying(false);

		if (bBlendOutCompleted)
		{
			// Simulate having Stopped
			NotifyStopped();
		}

		CurrentAnimationTimestamp = 0.0;
	}

	if ((CurrentKeyframeBoundaries != LastFrameKeyframeBoundaries) || AnimationNowComplete)
	{
		LastFrameKeyframeBoundaries = CurrentKeyframeBoundaries;

		const int32 LastKeyframePassed = AnimationNowComplete ? Keyframes.Num() - 1 : CurrentKeyframeBoundaries.FromIndex;
		const bool bWasInReverse = AnimationNowComplete ? false : CurrentKeyframeBoundaries.FromIndex > CurrentKeyframeBoundaries.ToIndex;

		NotifyKeyframeReached(LastKeyframePassed, bWasInReverse);
	}

	// We specifically don't want to fire this finished event if we we're "stopped"
	if (AnimationNowComplete && !bPlaying && !bBlendOutCompleted)
	{
		NotifyMovementComplete();
	}
}

void keyframed_movement_component::PostRepNotifies()
{
	Super::PostRepNotifies();

	if (ClientData.bReceivedCommand)
	{
		const double CommandTime = _PendingCommand.Get().CommandServerTime;
		const int32 Count = ClientData.CommandQueue.Num();
		int32 Index = 0;
		while (Index < Count && ClientData.CommandQueue[Index].CommandServerTime < _PendingCommand.Get().CommandServerTime)
		{
			Index++;
		}
		ClientData.CommandQueue.Insert(_PendingCommand.Get(), Index);
		ClientProcessCommandQueue();
	}

	ClientData.bReceivedCommand = false;
}

double keyframed_movement_component::GetServerWorldTimeSeconds() const
{
	const UWorld* World = GetWorld();

	if (World == nullptr)
	{
		return 0.0;
	}

	if (const AGameStateBase* GameState = World->GetGameState())
	{
		return GameState->GetServerWorldTimeSeconds();
	}

	return FPlatformTime::Seconds();
}

void keyframed_movement_component::SeekTo(FKeyframeIndexAndDirection& LastState, double SeekAheadTime, FKeyframeIndexAndDirection& OutCurrentState, double& OutElapsedTimeInCurrentState)
{
	// To find the current position, we start with the last known keyframe and treat it as starting at Time = 0
	// Then we simulate forward until SeekAheadTime is less than the time in the keyframe being considered
	// This function could made more performant in the case of large numbers of keyframes by precalculating
	// their starting animation timestamps and using that to simply look up the correct keyframe rather than 
	// visiting them all and computing a running animation time each lookup

	OutCurrentState = LastState;
	OutElapsedTimeInCurrentState = SeekAheadTime;

	double CurrentKeyframeTime = (LastState.bInReverse) ? Keyframes[LastState.Index + 1].Duration : Keyframes[LastState.Index].Duration;

	while (OutElapsedTimeInCurrentState > CurrentKeyframeTime)
	{
		OutElapsedTimeInCurrentState -= CurrentKeyframeTime;
		OutCurrentState = GetNextKeyframeIndexAndDirection(LastState);
		LastState = OutCurrentState;

		int32 LastStateKey = LastState.bInReverse ? LastState.Index + 1 : LastState.Index;
		if (ensure(LastStateKey >= 0 && LastStateKey < Keyframes.Num()))
		{
			CurrentKeyframeTime = Keyframes[LastStateKey].Duration;
		}
	}

	ensure(OutElapsedTimeInCurrentState >= 0.0);
}

void keyframed_movement_component::SeekTo(FKeyframeBoundaries& OutKeyframeBoundaries, double AnimationTimestamp, double& OutTimeInKeyframe)
{
	FKeyframeIndexAndDirection StartKeyframeIndexAndDirection{ 1, false };

	if (PlaybackMode == Ekeyframed_movement_playback_mode_native::PingPong && AnimationTimestamp >= SingleDirectionAnimationDuration)
	{
		AnimationTimestamp -= SingleDirectionAnimationDuration;
		StartKeyframeIndexAndDirection.Index = Keyframes.Num() - 2;
		StartKeyframeIndexAndDirection.bInReverse = true;
	}

	FKeyframeIndexAndDirection CurrentKeyframeIndexAndDirection{ 1, false };

	SeekTo(StartKeyframeIndexAndDirection, AnimationTimestamp, CurrentKeyframeIndexAndDirection, OutTimeInKeyframe);
	OutKeyframeBoundaries.ToIndex = CurrentKeyframeIndexAndDirection.Index;
	if (CurrentKeyframeIndexAndDirection.bInReverse)
	{
		OutKeyframeBoundaries.FromIndex = OutKeyframeBoundaries.ToIndex + 1;
	}
	else
	{
		OutKeyframeBoundaries.FromIndex = OutKeyframeBoundaries.ToIndex - 1;
	}
}

keyframed_movement_component::FKeyframeIndexAndDirection keyframed_movement_component::GetNextKeyframeIndexAndDirection(const FKeyframeIndexAndDirection& CurrentKeyframe)
{
	// Note: This can be moved into the keyframed_movement_playback_mode when we're ready to support replicated classes.

	FKeyframeIndexAndDirection Result{ INDEX_NONE, false };

	if (CurrentKeyframe.Index != INDEX_NONE)
	{
		switch (PlaybackMode)
		{
			case Ekeyframed_movement_playback_mode_native::OneShot:
			{
				if ((CurrentKeyframe.Index + 1) != Keyframes.Num())
				{
					Result.Index = CurrentKeyframe.Index + 1;
				}
				break;
			}
			case Ekeyframed_movement_playback_mode_native::Loop:
			{
				if ((CurrentKeyframe.Index + 1) == Keyframes.Num())
				{
					Result.Index = 1;
				}
				else
				{
					Result.Index = CurrentKeyframe.Index + 1;
				}
				break;
			}
			case Ekeyframed_movement_playback_mode_native::PingPong:
			{
				if (!CurrentKeyframe.bInReverse)
				{
					if ((CurrentKeyframe.Index + 1) == Keyframes.Num())
					{
						Result.bInReverse = true;
						// The new goal is the next-to-last keyframe since we just finished the last keyframe
						Result.Index = Keyframes.Num() - 2;
					}
					else
					{
						Result.Index = CurrentKeyframe.Index + 1;
					}
				}
				else
				{
					if ((CurrentKeyframe.Index - 1) < 0)
					{
						Result.Index = 1;
					}
					else
					{
						Result.Index = CurrentKeyframe.Index - 1;
						Result.bInReverse = true;
					}
				}
				break;
			}
			default:
			{
				check(false);
				break;
			}
		}
	}

	return Result;
}

void keyframed_movement_component::InterpolateAndApply(const FKeyframeBoundaries CurrentBoundaries, const double ElapsedTimeInKeyframe)
{
	if (Target == nullptr)
	{
		return;
	}
	
	if (ensure(CurrentBoundaries.FromIndex >= 0 && CurrentBoundaries.FromIndex < Keyframes.Num())
		&& ensure(CurrentBoundaries.ToIndex >= 0 && CurrentBoundaries.ToIndex < Keyframes.Num()))
	{
		const keyframed_movement_delta_native& ToKeyframe = Keyframes[CurrentBoundaries.ToIndex];
		const keyframed_movement_delta_native& FromKeyframe = Keyframes[CurrentBoundaries.FromIndex];

		const bool IsPlayingInReverse = CurrentBoundaries.ToIndex < CurrentBoundaries.FromIndex;
		const double KeyframeDuration = IsPlayingInReverse ? FromKeyframe.Duration : ToKeyframe.Duration;

		ensure(ElapsedTimeInKeyframe <= KeyframeDuration && ElapsedTimeInKeyframe >= 0.0);

		// Calculate the interpolation parameter and apply any easing
		double TimeParameter = FMath::Clamp(ElapsedTimeInKeyframe / KeyframeDuration, 0.0, 1.0);
		if (IsPlayingInReverse)
		{
			TimeParameter = 1 - TimeParameter;
		}

		const cubic_bezier_easing_function_native& Easing = IsPlayingInReverse ? FromKeyframe.Easing : ToKeyframe.Easing;
		double InterpolationParameter = Easing.Evaluate(TimeParameter);

		if (IsPlayingInReverse)
		{
			InterpolationParameter = 1 - InterpolationParameter;
		}

		const FTransform FromTransform = VerseSpatialMath::GetFTransform(FromKeyframe.Transform);
		const FTransform ToTransform = VerseSpatialMath::GetFTransform(ToKeyframe.Transform);

		// Update transforms as appropriate
		if (!FromTransform.Equals(ToTransform))
		{
			const FTransform NextTargetTransform = KeyframedMovementComponent::InterpolateTransform(FromTransform, ToTransform, InterpolationParameter);
			SetContextualTransform(VerseSpatialMath::CreateFromFTransform(NextTargetTransform));
		}
	}
}

IExecutionPhase* keyframed_movement_component::GetAnimationTickExecutionPhase() const
{
	if (const UWorld* World = GetWorld())
	{
		if (UWorldExecutionSubsystem* ExecSubsystem = World->GetSubsystem<UWorldExecutionSubsystem>())
		{
			return ExecSubsystem->GetPrePhysics();
		}
	}

	return nullptr;
}

void keyframed_movement_component::NotifyKeyframeReached(const int64 LastKeyframePassed, const bool bWasInReverse)
{
	OnKeyframedMovementKeyframeReachedNativeDelegate.Broadcast(LastKeyframePassed, bWasInReverse);

	if (subscribable_event_intrnl* Event = Cast<subscribable_event_intrnl>(KeyframeReachedEvent.Get().GetObject().Get()))
	{
		SCOPE_CYCLE_COUNTER(STAT_keyframed_movement_component_KeyframeReachedCallback);
		Event->Signal(FVerseValue(verse::tuple<int64, bool>{LastKeyframePassed, bWasInReverse}));
	}
}

void keyframed_movement_component::NotifyMovementComplete()
{
	OnKeyframedMovementCompleteNativeDelegate.Broadcast();

	if (subscribable_event_intrnl* Event = Cast<subscribable_event_intrnl>(FinishedEvent.Get().GetObject().Get()))
	{
		SCOPE_CYCLE_COUNTER(STAT_keyframed_movement_component_MovementCompleteCallback);
		Event->Signal(FVerseValue(verse::tuple<>{}));
	}
}

void keyframed_movement_component::NotifyStopped()
{
	if (subscribable_event_intrnl* Event = Cast<subscribable_event_intrnl>(StoppedEvent.Get().GetObject().Get()))
	{
		Event->Signal(FVerseValue(verse::tuple<>{}));
	}
}

void keyframed_movement_component::NotifyPlayed()
{
	if (subscribable_event_intrnl* Event = Cast<subscribable_event_intrnl>(PlayedEvent.Get().GetObject().Get()))
	{
		Event->Signal(FVerseValue(verse::tuple<>{}));
	}
}

void keyframed_movement_component::NotifyPaused()
{
	if (subscribable_event_intrnl* Event = Cast<subscribable_event_intrnl>(PausedEvent.Get().GetObject().Get()))
	{
		Event->Signal(FVerseValue(verse::tuple<>{}));
	}
}

/** Get the transform in a way that respects the active constraints. */
FVTransform keyframed_movement_component::GetContextualTransform() const
{
	FVTransform Transform = VerseSpatialMath::IdentityTransform();

	if (Target == nullptr)
	{
		return Transform;
	}

	TNotNull<entity*> TargetEntity = Target->GetEntityChecked();

	return  VerseSpatialMath::CreateFromFTransform(UE::SceneGraphAPI::GetLocalFTransform(TargetEntity));
}

/** Set the transform in a way that respects the active constraints. */
void keyframed_movement_component::SetContextualTransform(const FVTransform& Transform)
{
	// In order to layer this on top of movement driven by other sources:
	// 1) Take the last applied pose, and calculate the delta from it to Transform.
	// 2) Apply that delta to the result of GetContextualTransform.
	// 3) Update the last applied pose to be Transform
	// We will need to prevent transform_component from syncing down the server transform onto 
	// clients, as this ends up adding client displacement which we want to ignore in this case.
	// Worth investigating, but might be a non-starter if other things are moving the client around
	// with predicts code, causing divergence.

	if (Target == nullptr)
	{
		return;
	}

	TNotNull<entity*> TargetEntity = Target->GetEntityChecked();

	UE::SceneGraphAPI::SetLocalFTransform(TargetEntity, VerseSpatialMath::GetFTransform(Transform));
}

void keyframed_movement_component::SetAnimationTickEnabled(const bool bAnimationEnabled)
{
	// Skip if we're already properly ticking
	if (AnimationTickConnector.IsConnected() == bAnimationEnabled)
	{
		return;
	}

	if (bAnimationEnabled)
	{
		if (IExecutionPhase* ExecutionPhase = GetAnimationTickExecutionPhase())
		{
			AnimationTickConnector = ExecutionPhase->RegisterObject(this, static_cast<TUObjectExecuteFn>(&keyframed_movement_component::OnPrePhysics), FUpdateDependencies{});
		}
	}
	else if (FExecutionManager* Manager = FExecutionManager::TryGet())
	{
		// The world phase may already be gone at teardown; releasing the node only needs the manager
		Manager->Unregister(AnimationTickConnector);
	}
}

bool keyframed_movement_component::HasAuthority() const
{
	if (const UWorld* World = GetWorld())
	{
		return World->GetNetMode() == NM_DedicatedServer;
	}

	return false;
}

void keyframed_movement_component::SetPlaying(const bool bInPlaying)
{
	if (bInPlaying)
	{
		bBlendOutCompleted = false;
		SetAnimationTickEnabled(true);
	}
	else
	{
		if (HasAuthority() || ClientData.CommandQueue.IsEmpty())
		{
			SetAnimationTickEnabled(false);
		}
	}

	bPlaying = bInPlaying;
}

void keyframed_movement_component::BlendOutInternal(const double BlendOutDuration)
{
	if (HasAuthority())
	{
		// Case: We're already paused/stopped or the blendout would be zero duration, just Stop.
		if (IsPaused() || !IsPlaying() || BlendOutDuration <= 0.0 || !Target.IsValid())
		{
			StopInternal(true);
			return;
		}

		keyframed_movement_command_data NewPendingCommand = _PendingCommand.Get();
		NewPendingCommand.SetBlendOutCommand(GetServerWorldTimeSeconds(), BlendOutDuration);
		_PendingCommand.Set(NewPendingCommand, this);

		// Play state hasn't changed, we're still "Playing".
	}
}

void keyframed_movement_component::StopInternal(const bool bNotifyListenersOfStateChange)
{
	if (HasAuthority())
	{
		if (Target.IsValid())
		{
			keyframed_movement_command_data NewPendingCommand = _PendingCommand.Get();
			NewPendingCommand.SetHaltCommand(GetServerWorldTimeSeconds(), GetContextualTransform());
			_PendingCommand.Set(NewPendingCommand, this);
		}

		if (IsPlaying() || IsPaused())
		{
			if (Target.IsValid())
			{
				SetContextualTransform(_PendingCommand.Get().HaltTransform);
			}

			SetPlaying(false);
			CurrentAnimationTimestamp = 0.0;

			if (bNotifyListenersOfStateChange)
			{
				NotifyStopped();
			}
		}
	}
}

void keyframed_movement_component::OnRep__PendingCommand()
{
	ClientData.bReceivedCommand = true;
}

} // verse

