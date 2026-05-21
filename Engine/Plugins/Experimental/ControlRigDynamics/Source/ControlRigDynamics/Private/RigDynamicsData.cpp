// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigDynamicsData.h"

#include "RigDynamicsObjectVersion.h"

//======================================================================================================================
// Helpers shared by the ImportTextItem overrides further down. Rig graph pin defaults are stored as
// text and re-parsed against the current struct shape on load; when a field's type or enum value
// changes underneath that stored text the property parser cannot recover (CoreRedirects only handle
// renames, not type changes). These helpers locate legacy tokens in the raw struct text and rewrite
// them into the modern shape before delegating to the default importer.
//======================================================================================================================
namespace
{
	// Walks from the next non-whitespace TCHAR past Start, expects to find an opening '(' and returns
	// the matching ')'. Honours double-quoted strings so embedded parens inside FName / FString values
	// do not confuse the depth counter. Returns nullptr if the input is malformed.
	const TCHAR* FindStructTextClose(const TCHAR* Start)
	{
		const TCHAR* P = Start;
		while (*P && FChar::IsWhitespace(*P))
		{
			++P;
		}
		if (*P != TCHAR('('))
		{
			return nullptr;
		}
		int32 Depth = 1;
		++P;
		bool bInString = false;
		while (*P && Depth > 0)
		{
			const TCHAR C = *P;
			if (bInString)
			{
				if (C == TCHAR('\\') && P[1])
				{
					++P;
				}
				else if (C == TCHAR('"'))
				{
					bInString = false;
				}
			}
			else if (C == TCHAR('"'))
			{
				bInString = true;
			}
			else if (C == TCHAR('('))
			{
				++Depth;
			}
			else if (C == TCHAR(')'))
			{
				--Depth;
			}
			++P;
		}
		return Depth == 0 ? P - 1 : nullptr;
	}

	// Rewrites `<FieldName>=<scalar>[,)]` to `<FieldName>=(X=<scalar>,Y=<scalar>,Z=<scalar>)`. Skips
	// occurrences where the value already starts with '(' (already FVector text). Returns true if any
	// occurrence was rewritten.
	bool UpgradeScalarFieldToFVector(FString& Text, const TCHAR* FieldName)
	{
		const FString Needle = FString::Printf(TEXT("%s="), FieldName);
		bool bRewrote = false;
		FString Result;
		Result.Reserve(Text.Len() + 32);
		int32 Cursor = 0;
		while (Cursor < Text.Len())
		{
			const int32 Pos = Text.Find(Needle, ESearchCase::CaseSensitive, ESearchDir::FromStart, Cursor);
			if (Pos == INDEX_NONE)
			{
				Result.AppendChars(*Text + Cursor, Text.Len() - Cursor);
				break;
			}
			Result.AppendChars(*Text + Cursor, Pos - Cursor + Needle.Len());
			int32 ValStart = Pos + Needle.Len();
			while (ValStart < Text.Len() && FChar::IsWhitespace(Text[ValStart]))
			{
				++ValStart;
			}
			if (ValStart < Text.Len() && Text[ValStart] == TCHAR('('))
			{
				// Already FVector form - leave alone.
				Cursor = ValStart;
				continue;
			}
			int32 ValEnd = ValStart;
			while (ValEnd < Text.Len() && Text[ValEnd] != TCHAR(',') && Text[ValEnd] != TCHAR(')'))
			{
				++ValEnd;
			}
			const FString Scalar = Text.Mid(ValStart, ValEnd - ValStart).TrimStartAndEnd();
			Result.Appendf(TEXT("(X=%s,Y=%s,Z=%s)"), *Scalar, *Scalar, *Scalar);
			Cursor = ValEnd;
			bRewrote = true;
		}
		if (bRewrote)
		{
			Text = MoveTemp(Result);
		}
		return bRewrote;
	}

	// Rewrites `<FieldName>=<OldValue>` to `<FieldName>=<NewValue>` (matching only the enum-style
	// identifier - no leading parens). Returns true if any occurrence was rewritten.
	bool ReplaceEnumValue(FString& Text, const TCHAR* FieldName, const TCHAR* OldValue, const TCHAR* NewValue)
	{
		const FString Needle = FString::Printf(TEXT("%s=%s"), FieldName, OldValue);
		const FString Replacement = FString::Printf(TEXT("%s=%s"), FieldName, NewValue);
		const int32 ReplacedCount = Text.ReplaceInline(*Needle, *Replacement, ESearchCase::CaseSensitive);
		return ReplacedCount > 0;
	}
}

//======================================================================================================================
FArchive& operator <<(FArchive& Ar, FRigDynamicsParticleProperties& Data)
{
	Ar << Data.Radius;
	Ar << Data.Mass;
	Ar << Data.MovementType;
	Ar << Data.GravityMultiplier;
	Ar << Data.Strength;
	Ar << Data.DampingRatio;
	Ar << Data.ExtraDamping;
	Ar << Data.TargetVelocityInfluence;
	if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) >= FRigDynamicsObjectVersion::TargetModeFloat)
	{
		Ar << Data.TargetMode;
	}
	else
	{
		// Ignore old data (we have no legacy assets)
		uint8 LegacyTargetMode = 1;
		Ar << LegacyTargetMode;
	}
	if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) >= FRigDynamicsObjectVersion::AngleLimit)
	{
		Ar << Data.AngleLimit;
		Ar << Data.AngleLimitStrength;
	}
	if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) >= FRigDynamicsObjectVersion::NoCollisionColliders)
	{
		Ar << Data.NoCollisionColliders;
	}
	if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) >= FRigDynamicsObjectVersion::CollisionParticles)
	{
		Ar << Data.CollisionParticles;
	}
	if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) >= FRigDynamicsObjectVersion::CollideWithColliders)
	{
		Ar << Data.bCollideWithColliders;
	}
	if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) >= FRigDynamicsObjectVersion::ParticleDrag)
	{
		// Field was renamed from Drag to Damping in AccelerationModeAndDamping; on-disk bytes unchanged.
		Ar << Data.Damping;
	}
	if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) >= FRigDynamicsObjectVersion::Confiners)
	{
		Ar << Data.Confiners;
	}
	if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) >= FRigDynamicsObjectVersion::AccelerationModeAndDamping)
	{
		Ar << Data.bAccelerationMode;
		Ar << Data.bScaleDampingByInverseMass;
	}
	else if (Ar.IsLoading())
	{
		// Preserve current behaviour for legacy saves: the existing XPBD math is already acceleration
		// mode, and the legacy Drag field was always mass-scaled.
		Data.bAccelerationMode = true;
		Data.bScaleDampingByInverseMass = true;
	}
	return Ar;
}

//======================================================================================================================
FArchive& operator <<(FArchive& Ar, FRigDynamicsShapeBox& Data)
{
	Ar << Data.Name;
	Ar << Data.TM;
	Ar << Data.Extents;
	return Ar;
}

//======================================================================================================================
FArchive& operator <<(FArchive& Ar, FRigDynamicsShapeCapsule& Data)
{
	Ar << Data.Name;
	Ar << Data.TM;
	Ar << Data.Radius;
	Ar << Data.Length;
	return Ar;
}

//======================================================================================================================
FArchive& operator <<(FArchive& Ar, FRigDynamicsShapePlane& Data)
{
	Ar << Data.Name;
	if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) >= FRigDynamicsObjectVersion::PlaneDefinition)
	{
		Ar << Data.TM;
	}
	else
	{
		FVector Junk;
		Ar << Junk;
		Ar << Junk;
	}
	if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) >= FRigDynamicsObjectVersion::PlaneExtents)
	{
		Ar << Data.Extents;
	}
	return Ar;
}

//======================================================================================================================
FArchive& operator <<(FArchive& Ar, FRigDynamicsShapeCollection& Data)
{
	Ar << Data.Boxes;
	Ar << Data.Capsules;
	Ar << Data.Planes;
	return Ar;
}

//======================================================================================================================
FArchive& operator <<(FArchive& Ar, FRigDynamicsSimulationDragSettings& Data)
{
	if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) >= FRigDynamicsObjectVersion::SimulationAdditionalDrag)
	{
		// Field was renamed from AdditionalDrag to AdditionalDamping in AccelerationModeAndDamping;
		// on-disk bytes unchanged.
		Ar << Data.AdditionalDamping;
	}
	// Older saves leave AdditionalDamping at the constructor default of 0 (no global drag baseline).
	Ar << Data.LinearDampingMultiplier;
	Ar << Data.AngularDampingMultiplier;
	Ar << Data.ExternalLinearVelocity;
	Ar << Data.ExternalAngularVelocity;
	Ar << Data.ExternalTurbulenceVelocity;
	if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) >= FRigDynamicsObjectVersion::MotionScalingAndPerAxisClamps)
	{
		Ar << Data.ExternalVelocitySpace;
	}
	// Older saves leave ExternalVelocitySpace at constructor default (World), matching legacy.
	return Ar;
}

//======================================================================================================================
FArchive& operator <<(FArchive& Ar, FRigDynamicsInertialForceSettings& Data)
{
	Ar << Data.Amount;
	if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) >= FRigDynamicsObjectVersion::InertialForcePerTermAmounts)
	{
		Ar << Data.LinearEulerAmount;
		Ar << Data.AngularEulerAmount;
		Ar << Data.CentrifugalAmount;
		Ar << Data.CoriolisAmount;
	}
	// Older saves leave the per-term multipliers at their constructor default of 1.0, which
	// reproduces the legacy single-knob behaviour exactly.
	return Ar;
}

//======================================================================================================================
FArchive& operator <<(FArchive& Ar, FRigDynamicsSimulationSpaceMotion& Data)
{
	const bool bNewLayout =
		Ar.CustomVer(FRigDynamicsObjectVersion::GUID) >= FRigDynamicsObjectVersion::MotionScalingAndPerAxisClamps;

	if (bNewLayout)
	{
		Ar << Data.ScaleAndClampingSpace;
		Ar << Data.LinearMotionScale;
		Ar << Data.AngularMotionScale;
		Ar << Data.bClampLinearVelocity;
		Ar << Data.MaxLinearVelocity;
		Ar << Data.bClampAngularVelocity;
		Ar << Data.MaxAngularVelocity;
		Ar << Data.bClampLinearAcceleration;
		Ar << Data.MaxLinearAcceleration;
		Ar << Data.bClampAngularAcceleration;
		Ar << Data.MaxAngularAcceleration;
	}
	else
	{
		// Legacy: float VerticalMotionScale, float MaxLinearVelocity, float MaxLinearAcceleration.
		// (Save() always writes the new layout - this branch is read-only by construction.)
		float LegacyVerticalMotionScale   = 1.0f;
		float LegacyMaxLinearVelocity     = 10000.0f;
		float LegacyMaxLinearAcceleration = 10000.0f;

		Ar << LegacyVerticalMotionScale;
		Ar << Data.bClampLinearVelocity;
		Ar << LegacyMaxLinearVelocity;
		Ar << Data.bClampAngularVelocity;
		Ar << Data.MaxAngularVelocity;
		Ar << Data.bClampLinearAcceleration;
		Ar << LegacyMaxLinearAcceleration;
		Ar << Data.bClampAngularAcceleration;
		Ar << Data.MaxAngularAcceleration;

		// Upgrade: old behaviour was Z-only scale + sphere-magnitude clamp, both in world space.
		// Cube-circumscribing-sphere mapping for the clamps keeps every legacy-allowed value allowed.
		Data.ScaleAndClampingSpace    = ERigDynamicsSimulationSpace::World;
		Data.LinearMotionScale     = FVector(1.0f, 1.0f, LegacyVerticalMotionScale);
		Data.AngularMotionScale    = 1.0f;
		Data.MaxLinearVelocity     = FVector(LegacyMaxLinearVelocity);
		Data.MaxLinearAcceleration = FVector(LegacyMaxLinearAcceleration);
	}

	Ar << Data.InertialForces;
	Ar << Data.Drag;
	return Ar;
}

//======================================================================================================================
bool FRigDynamicsSimulationSpaceMotion::ImportTextItem(const TCHAR*& Buffer, int32 PortFlags, UObject* OwnerObject, FOutputDevice* ErrorText)
{
	const TCHAR* CloseParen = FindStructTextClose(Buffer);
	if (!CloseParen)
	{
		return false;
	}

	FString Slice;
	Slice.AppendChars(Buffer, static_cast<int32>(CloseParen - Buffer + 1));

	bool bRewrote = false;
	bRewrote |= UpgradeScalarFieldToFVector(Slice, TEXT("MaxLinearVelocity"));
	bRewrote |= UpgradeScalarFieldToFVector(Slice, TEXT("MaxLinearAcceleration"));
	if (!bRewrote)
	{
		return false;
	}

	const TCHAR* RewrittenBuffer = *Slice;
	StaticStruct()->ImportText(RewrittenBuffer, this, OwnerObject, PortFlags, ErrorText,
		StaticStruct()->GetName(), /*bAllowNativeOverride=*/false);

	Buffer = CloseParen + 1;
	return true;
}

//======================================================================================================================
FArchive& operator <<(FArchive& Ar, FRigDynamicsTeleportDetectionSettings& Data)
{
	Ar << Data.bFromPositionChange;
	Ar << Data.PositionChangeThreshold;
	Ar << Data.bFromOrientationChange;
	Ar << Data.OrientationChangeThreshold;
	Ar << Data.bFromLinearAcceleration;
	Ar << Data.LinearAccelerationThreshold;
	Ar << Data.bFromAngularAcceleration;
	Ar << Data.AngularAccelerationThreshold;
	return Ar;
}

//======================================================================================================================
// Drains the bytes of a pre-SimulationSpaceRegrouping FRigDynamicsSimulationSpaceSettings record.
// All values are discarded. Mirrors the layout the old operator<< wrote so subsequent fields in
// the parent archive stay aligned.
void DrainLegacySimulationSpaceSettings(FArchive& Ar)
{
	float   LegacySpaceMovementAmount = 0.0f;
	float   LegacyVelocityScaleZ = 0.0f;
	bool    LegacyBool = false;
	float   LegacyFloat = 0.0f;

	Ar << LegacySpaceMovementAmount;
	Ar << LegacyVelocityScaleZ;
	Ar << LegacyBool; Ar << LegacyFloat;   // bClampLinearVelocity      / MaxLinearVelocity
	Ar << LegacyBool; Ar << LegacyFloat;   // bClampAngularVelocity     / MaxAngularVelocity
	Ar << LegacyBool; Ar << LegacyFloat;   // bClampLinearAcceleration  / MaxLinearAcceleration
	Ar << LegacyBool; Ar << LegacyFloat;   // bClampAngularAcceleration / MaxAngularAcceleration
	Ar << LegacyFloat;                     // LinearAccelerationThresholdForTeleport
	Ar << LegacyFloat;                     // AngularAccelerationThresholdForTeleport
	Ar << LegacyFloat;                     // PositionChangeThresholdForTeleport
	Ar << LegacyFloat;                     // OrientationChangeThresholdForTeleport
	if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) >= FRigDynamicsObjectVersion::TeleportFlags)
	{
		Ar << LegacyBool;                  // bTeleportFromLinearAcceleration
		Ar << LegacyBool;                  // bTeleportFromAngularAcceleration
		Ar << LegacyBool;                  // bTeleportFromPositionChange
		Ar << LegacyBool;                  // bTeleportFromOrientationChange
	}
	if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) < FRigDynamicsObjectVersion::DragSettings)
	{
		// Even older: drag fields were inside FRigDynamicsSimulationSpaceSettings.
		FVector LegacyVector;
		Ar << LegacyFloat;                 // LegacyLinearDragMultiplier
		Ar << LegacyFloat;                 // LegacyAngularDragMultiplier
		Ar << LegacyVector;                // LegacyExternalLinearDrag
		Ar << LegacyVector;                // LegacyExternalLinearVelocity
		Ar << LegacyVector;                // LegacyExternalAngularVelocity
		Ar << LegacyVector;                // LegacyExternalTurbulenceVelocity
	}
}

//======================================================================================================================
// Translates the legacy combined SimulationSpaceSettings struct into the new SpaceMotion +
// TeleportDetection. The legacy SpaceMovementAmount was a single master scalar on all four
// inertial pseudo-forces, which now corresponds to FRigDynamicsInertialForceSettings::Amount; the
// per-term gains are left at their constructor default of 1.0 so the legacy behaviour is preserved
// exactly. SpaceMotion.Drag is intentionally untouched - in the legacy pin layout drag came from
// a separate FRigDynamicsSimulationDragSettings pin and the caller assigns it directly.
void ConvertLegacyDynamicsSimulationSpaceSettings(
	const FRigDynamicsSimulationSpaceSettings& In,
	FRigDynamicsSimulationSpaceMotion&         OutMotion,
	FRigDynamicsTeleportDetectionSettings&     OutTeleport)
{
	// Arguably the original was "world", because it was a "vertical scale". However, in practice,
	// users will probably find that component is more useful, and the z-up direction will likely be
	// the same anyway.
	OutMotion.ScaleAndClampingSpace        = ERigDynamicsSimulationSpace::Component;
	OutMotion.LinearMotionScale            = FVector(1.0f, 1.0f, In.VelocityScaleZ);
	OutMotion.AngularMotionScale           = 1.0f;
	OutMotion.bClampLinearVelocity         = In.bClampLinearVelocity;
	OutMotion.MaxLinearVelocity            = FVector(In.MaxLinearVelocity);
	OutMotion.bClampAngularVelocity        = In.bClampAngularVelocity;
	OutMotion.MaxAngularVelocity           = In.MaxAngularVelocity;
	OutMotion.bClampLinearAcceleration     = In.bClampLinearAcceleration;
	OutMotion.MaxLinearAcceleration        = FVector(In.MaxLinearAcceleration);
	OutMotion.bClampAngularAcceleration    = In.bClampAngularAcceleration;
	OutMotion.MaxAngularAcceleration       = In.MaxAngularAcceleration;
	OutMotion.InertialForces.Amount        = In.SpaceMovementAmount;

	OutTeleport.bFromLinearAcceleration       = In.bTeleportFromLinearAcceleration;
	OutTeleport.LinearAccelerationThreshold   = In.LinearAccelerationThresholdForTeleport;
	OutTeleport.bFromAngularAcceleration      = In.bTeleportFromAngularAcceleration;
	OutTeleport.AngularAccelerationThreshold  = In.AngularAccelerationThresholdForTeleport;
	OutTeleport.bFromPositionChange           = In.bTeleportFromPositionChange;
	OutTeleport.PositionChangeThreshold       = In.PositionChangeThresholdForTeleport;
	OutTeleport.bFromOrientationChange        = In.bTeleportFromOrientationChange;
	OutTeleport.OrientationChangeThreshold    = In.OrientationChangeThresholdForTeleport;
}

//======================================================================================================================
FArchive& operator <<(FArchive& Ar, FRigDynamicsSolverSettings& Data)
{
	Ar << Data.Gravity;
	Ar << Data.MaxTimeStep;
	Ar << Data.MaxNumSteps;
	Ar << Data.NumIterations;
	Ar << Data.NumConstraintSubIterations;
	if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) >= FRigDynamicsObjectVersion::BonePositionAndOrientationSetting)
	{
		Ar << Data.bReadBoneOrientations;
		Ar << Data.bReadBonePositions;
	}
	if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) >= FRigDynamicsObjectVersion::SimulationSpace)
	{
		Ar << Data.SimulationSpace;
		if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) < FRigDynamicsObjectVersion::RemoveSolverLevelColliders)
		{
			// Legacy: CollisionSpace + solver-level Colliders were removed. Drain the bytes so
			// subsequent fields stay aligned; the values are discarded.
			ERigDynamicsSimulationSpace LegacyCollisionSpace = ERigDynamicsSimulationSpace::Component;
			Ar << LegacyCollisionSpace;
		}
		Ar << Data.ReferenceBone;
		if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) < FRigDynamicsObjectVersion::RemoveSolverLevelColliders)
		{
			FRigDynamicsShapeCollection LegacyColliders;
			Ar << LegacyColliders;
		}
	}
	if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) >= FRigDynamicsObjectVersion::ResetDetection)
	{
		Ar << Data.PositionThresholdForReset;
		Ar << Data.KinematicSpeedThresholdForReset;
	}
	if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) >= FRigDynamicsObjectVersion::ResetFlags)
	{
		Ar << Data.bResetFromPosition;
		Ar << Data.bResetFromKinematicSpeed;
	}
	else if (Ar.IsLoading())
	{
		// Pre-ResetFlags the gate was "threshold > 0" - infer the toggle from the loaded value.
		Data.bResetFromPosition       = Data.PositionThresholdForReset       > 0.0f;
		Data.bResetFromKinematicSpeed = Data.KinematicSpeedThresholdForReset > 0.0f;
	}
	if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) >= FRigDynamicsObjectVersion::EvaluationIntervalReset)
	{
		Ar << Data.bResetFromEvaluationInterval;
		Ar << Data.EvaluationIntervalThresholdForReset;
	}
	return Ar;
}

//======================================================================================================================
bool FRigDynamicsSolverSettings::ImportTextItem(const TCHAR*& Buffer, int32 PortFlags, UObject* OwnerObject, FOutputDevice* ErrorText)
{
	const TCHAR* CloseParen = FindStructTextClose(Buffer);
	if (!CloseParen)
	{
		return false;
	}

	FString Slice;
	Slice.AppendChars(Buffer, static_cast<int32>(CloseParen - Buffer + 1));

	const bool bRewrote = ReplaceEnumValue(Slice, TEXT("SimulationSpace"), TEXT("SpaceBone"), TEXT("ReferenceBone"));
	if (!bRewrote)
	{
		return false;
	}

	const TCHAR* RewrittenBuffer = *Slice;
	StaticStruct()->ImportText(RewrittenBuffer, this, OwnerObject, PortFlags, ErrorText,
		StaticStruct()->GetName(), /*bAllowNativeOverride=*/false);

	Buffer = CloseParen + 1;
	return true;
}
