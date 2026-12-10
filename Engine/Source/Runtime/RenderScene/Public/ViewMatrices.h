// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Math/MirrorMatrix.h"
#include "StereoscopicPass.h"

struct FFirstPersonParameters
{
	/** FOV correction factor applied to the first person transform used on primitives tagged as "IsFirstPerson". This should be computed as tan(SceneFOVRadians * 0.5) / tan(FirstPersonFOVRadians * 0.5). */
	float FOVCorrectionFactor = 1.0f;

	/** The scale to apply to primitives tagged as "IsFirstPerson". This is used to scale down primitives towards the camera such that they are small enough not to intersect with the scene. */
	float Scale = 1.0f;

	/** If bUseParameters is true, FOV and Scale should be applied to primitives tagged as "IsFirstPerson". */
	bool bUseParameters = false;

	FFirstPersonParameters() = default;
	FFirstPersonParameters(float InFOVCorrectionFactor, float InScale, bool bInUseParameters) : FOVCorrectionFactor(InFOVCorrectionFactor), Scale(InScale), bUseParameters(bInUseParameters) {}
};

struct FViewMatrices
{
	struct FMinimalInitializer
	{
		FMatrix ViewRotationMatrix = FMatrix::Identity;
		FMatrix ProjectionMatrix = FMatrix::Identity; // ViewToClip
		FVector ViewOrigin = FVector::ZeroVector;
		FIntRect ConstrainedViewRect = FIntRect(0, 0, 0, 0);
		FVector CameraToViewTarget = FVector::ZeroVector;
		EStereoscopicPass StereoPass = EStereoscopicPass::eSSP_FULL;
		FFirstPersonParameters FirstPersonParams = {};
	};

	FViewMatrices()
	{
		ViewToClip.SetIdentity();
		ViewToClipNoAA.SetIdentity();
		ClipToView.SetIdentity();
		WorldToView.SetIdentity();
		ViewToWorld.SetIdentity();
		WorldToClip.SetIdentity();
		ClipToWorld.SetIdentity();
		HMDViewMatrixNoRoll.SetIdentity();
		TranslatedViewMatrix.SetIdentity();
		InvTranslatedViewMatrix.SetIdentity();
		OverriddenTranslatedViewMatrix.SetIdentity();
		OverriddenInvTranslatedViewMatrix.SetIdentity();
		TranslatedWorldToClip.SetIdentity();
		ClipToTranslatedWorld.SetIdentity();
		ScreenToClipMatrix.SetIdentity();
		WorldToFirstPerson.SetIdentity();
		FirstPersonToWorld.SetIdentity();
		PreViewTranslation = FVector::ZeroVector;
		ViewOrigin = FVector::ZeroVector;
		CameraToViewTarget = FVector::ZeroVector;
		ProjectionScale = FVector2D::ZeroVector;
		TemporalAAProjectionJitter = FVector2D::ZeroVector;
		ScreenScale = 1.f;
	}

	RENDERSCENE_API FViewMatrices(const FMinimalInitializer& Initializer);

private:
	void Init(const FMinimalInitializer& Initializer);

	/** ProjectionMatrix : UE projection matrix projects such that clip space Z=1 is the near plane, and Z=0 is the infinite far plane. */
	FMatrix		ViewToClip;
	/** ProjectionNoAAMatrix : UE projection matrix projects such that clip space Z=1 is the near plane, and Z=0 is the infinite far plane. Don't apply any AA jitter */
	FMatrix		ViewToClipNoAA;
	/** InvProjectionMatrix : UE projection matrix projects such that clip space Z=1 is the near plane, and Z=0 is the infinite far plane. */
	FMatrix		ClipToView;
	// ViewMatrix..
	FMatrix		WorldToView;
	// InvViewMatrix..
	FMatrix		ViewToWorld;
	// ViewProjectionMatrix : UE projection matrix projects such that clip space Z=1 is the near plane, and Z=0 is the infinite far plane. */
	FMatrix		WorldToClip;
	// InvViewProjectionMatrix : UE projection matrix projects such that clip space Z=1 is the near plane, and Z=0 is the infinite far plane. */
	FMatrix		ClipToWorld;
	// HMD WorldToView with roll removed
	FMatrix		HMDViewMatrixNoRoll;
	/** WorldToView with PreViewTranslation. */
	FMatrix		TranslatedViewMatrix;
	/** ViewToWorld with PreViewTranslation. */
	FMatrix		InvTranslatedViewMatrix;
	/** WorldToView with PreViewTranslation. */
	FMatrix		OverriddenTranslatedViewMatrix;
	/** ViewToWorld with PreViewTranslation. */
	FMatrix		OverriddenInvTranslatedViewMatrix;
	/** TranslatedViewProjectionMatrix: The view-projection transform, starting from world-space points translated by -ViewOrigin. */
	FMatrix		TranslatedWorldToClip;
	/** InvTranslatedViewProjectionMatrix: The inverse view-projection transform, ending with world-space points translated by -ViewOrigin. */
	FMatrix		ClipToTranslatedWorld;
	/** The screen to clip matrix (defined depending on whether this is a perspective or ortho projection view)*/
	FMatrix		ScreenToClipMatrix;
	/** Scale and shear to avoid first person primitives to clip with the scene and to achieve a first person specific FOV. Transforms from world space to first person "space". */
	FMatrix		WorldToFirstPerson;
	/** Inverse FirstPersonTransform. Transforms from first person "space" to world space. */
	FMatrix		FirstPersonToWorld;
	/** The translation to apply to the world before TranslatedViewProjectionMatrix. Usually it is -ViewOrigin but with rereflections this can differ */
	FVector		PreViewTranslation;
	/** The camera/viewport location in world space */
	FVector		ViewOrigin;
	/** The current view target's location proportional to the camera location */
	FVector		CameraToViewTarget;
	/** Scale applied by the projection matrix in X and Y. */
	FVector2D	ProjectionScale;
	/** TemporalAA jitter offset currently stored in the projection matrix */
	FVector2D	TemporalAAProjectionJitter;

	/**
	 * Scale factor to use when computing the size of a sphere in pixels.
	 * 
	 * A common calculation is to determine the size of a sphere in pixels when projected on the screen:
	 *		ScreenRadius = max(0.5 * ViewSizeX * ProjMatrix[0][0], 0.5 * ViewSizeY * ProjMatrix[1][1]) * SphereRadius / ProjectedSpherePosition.W
	 * Instead you can now simply use:
	 *		ScreenRadius = ScreenScale * SphereRadius / ProjectedSpherePosition.W
	 */
	float ScreenScale;

	/** Depth test scaling; differs between perspective and orthographic  */
	float PerProjectionDepthThicknessScale;

	/** Parameters controlling the rendering (FOV and scale) of first person primitives. */
	FFirstPersonParameters FirstPersonParams;

	//
	// World = TranslatedWorld - PreViewTranslation
	// TranslatedWorld = World + PreViewTranslation
	// 

	// ----------------

public:
	RENDERSCENE_API void UpdateViewMatrix(const FVector& ViewLocation, const FRotator& ViewRotation);

	RENDERSCENE_API void UpdatePlanarReflectionViewMatrix(const FViewMatrices& SourceViewMatrices, const FMirrorMatrix& MirrorMatrix);

	const FMatrix& GetViewToClip() const
	{
		return ViewToClip;
	}

	const FMatrix& GetViewToClipNoAA() const
	{
		return ViewToClipNoAA;
	}

	const FMatrix& GetClipToView() const
	{
		return ClipToView;
	}

	const FMatrix& GetWorldToView() const
	{
		return WorldToView;
	}

	const FMatrix& GetViewToWorld() const
	{
		return ViewToWorld;
	}

	const FMatrix& GetWorldToClip() const
	{
		return WorldToClip;
	}

	const FMatrix& GetClipToWorld() const
	{
		return ClipToWorld;
	}
	
	inline const FMatrix& GetHMDViewMatrixNoRoll() const
	{
		return HMDViewMatrixNoRoll;
	}
	
	inline const FMatrix& GetTranslatedViewMatrix() const
	{
		return TranslatedViewMatrix;
	}

	inline const FMatrix& GetInvTranslatedViewMatrix() const
	{
		return InvTranslatedViewMatrix;
	}

	inline const FMatrix& GetOverriddenTranslatedViewMatrix() const
	{
		return OverriddenTranslatedViewMatrix;
	}

	inline const FMatrix& GetOverriddenInvTranslatedViewMatrix() const
	{
		return OverriddenInvTranslatedViewMatrix;
	}

	const FMatrix& GetTranslatedWorldToClip() const
	{
		return TranslatedWorldToClip;
	}

	const FMatrix& GetClipToTranslatedWorld() const
	{
		return ClipToTranslatedWorld;
	}

	inline const FMatrix& GetScreenToClipMatrix() const
	{
		return ScreenToClipMatrix;
	}

	const FMatrix& GetWorldToFirstPerson() const
	{
		return WorldToFirstPerson;
	}

	const FMatrix& GetFirstPersonToWorld() const
	{
		return FirstPersonToWorld;
	}

	inline float GetFirstPersonScale() const
	{
		return FirstPersonParams.bUseParameters ? FirstPersonParams.Scale : 1.0f;
	}

	inline const FVector& GetPreViewTranslation() const
	{
		return PreViewTranslation;
	}
	
	inline const FVector& GetViewOrigin() const
	{
		return ViewOrigin;
	}

	inline const FVector& GetCameraToViewTarget() const
	{
		return CameraToViewTarget;
	}

	inline float GetScreenScale() const
	{
		return ScreenScale;
	}

	inline const FVector2D& GetProjectionScale() const
	{
		return ProjectionScale;
	} 

	/** @return true:perspective, false:orthographic */
	inline bool IsPerspectiveProjection() const
	{
		return ViewToClip.M[3][3] < 1.0f;
	}

	inline FVector2f GetInvTanHalfFov() const
	{
		//No concept of FOV for orthographic projection so only return perspective related values or 1.0f
		if (IsPerspectiveProjection())
		{
			return FVector2f(static_cast<float>(ViewToClip.M[0][0]), static_cast<float>(ViewToClip.M[1][1]));
		}
		return  FVector2f(1.0f, 1.0f);
	}

	inline FVector2f GetTanHalfFov() const
	{
		//No concept of FOV for orthographic projection so only return perspective related values or 1.0f
		if (IsPerspectiveProjection())
		{
			return FVector2f(static_cast<float>(ClipToView.M[0][0]), static_cast<float>(ClipToView.M[1][1]));
		}
		return  FVector2f(1.0f,1.0f);
	}

	//Used for initializing the View Uniform Buffer TanAndInvTanHalfFOV variable without repeated calls to IsPerspectiveProjection
	inline FVector4f GetTanAndInvTanHalfFOV() const
	{
		//No concept of FOV for orthographic projection so only return perspective related values or 1.0f
		if (IsPerspectiveProjection())
		{
			return FVector4f(static_cast<float>(ClipToView.M[0][0]), //ClipToView[0][0] - X axis
							 static_cast<float>(ClipToView.M[1][1]), //ClipToView[1][1] - Y axis
							 static_cast<float>(ViewToClip.M[0][0]), //ViewToClip[0][0] - 1/X axis
							 static_cast<float>(ViewToClip.M[1][1])); //ViewToClip[1][1] - 1/Y axis
		}
		return FVector4f(1.0f, 1.0f, 1.0f, 1.0f);
	}

	inline float GetPerProjectionDepthThicknessScale() const
	{
		return PerProjectionDepthThicknessScale;
	}

	FMatrix ScreenToClipProjectionMatrix() const;

	/**
	 * Replaces the translated view transform and the world to view transform.
	 * The view origin, projection and translated view projection keep their current values.
	 */
	RENDERSCENE_API void OverrideTranslatedViewMatrix(const FMatrix& InTranslatedViewMatrix);

	void SaveProjectionNoAAMatrix()
	{
		ViewToClipNoAA = ViewToClip;
	}

	void HackAddTemporalAAProjectionJitter(const FVector2D& InTemporalAAProjectionJitter)
	{
		ensureMsgf(TemporalAAProjectionJitter.X == 0.0f && TemporalAAProjectionJitter.Y == 0.0f,
			TEXT("These view matrices already have a temporal AA jitter of (%f, %f). HackRemoveTemporalAAProjectionJitter must run before adding another."),
			TemporalAAProjectionJitter.X, TemporalAAProjectionJitter.Y);

		TemporalAAProjectionJitter = InTemporalAAProjectionJitter;

		if (IsPerspectiveProjection())
		{
			ViewToClip.M[2][0] += TemporalAAProjectionJitter.X;
			ViewToClip.M[2][1] += TemporalAAProjectionJitter.Y;
		}
		else
		{
			ViewToClip.M[3][0] += TemporalAAProjectionJitter.X;
			ViewToClip.M[3][1] += TemporalAAProjectionJitter.Y;
		}
		ClipToView = InvertProjectionMatrix(ViewToClip);

		RecomputeDerivedMatrices();
	}

	void HackRemoveTemporalAAProjectionJitter()
	{
		if (IsPerspectiveProjection())
		{
			ViewToClip.M[2][0] -= TemporalAAProjectionJitter.X;
			ViewToClip.M[2][1] -= TemporalAAProjectionJitter.Y;
		}
		else
		{
			ViewToClip.M[3][0] -= TemporalAAProjectionJitter.X;
			ViewToClip.M[3][1] -= TemporalAAProjectionJitter.Y;
		}
		ClipToView = InvertProjectionMatrix(ViewToClip);

		TemporalAAProjectionJitter = FVector2D::ZeroVector;
		RecomputeDerivedMatrices();
	}

	const FMatrix ComputeProjectionNoAAMatrix() const
	{
		FMatrix ProjNoAAMatrix = ViewToClip;

		if (IsPerspectiveProjection())
		{
			ProjNoAAMatrix.M[2][0] -= TemporalAAProjectionJitter.X;
			ProjNoAAMatrix.M[2][1] -= TemporalAAProjectionJitter.Y;
		}
		else
		{
			ProjNoAAMatrix.M[3][0] -= TemporalAAProjectionJitter.X;
			ProjNoAAMatrix.M[3][1] -= TemporalAAProjectionJitter.Y;
		}

		return ProjNoAAMatrix;
	}

	inline const FVector2D GetTemporalAAJitter() const
	{
		return TemporalAAProjectionJitter;
	}

	const FMatrix ComputeViewRotationProjectionMatrix() const
	{
		return WorldToView.RemoveTranslation() * ViewToClip;
	}
	
	const FMatrix ComputeInvProjectionNoAAMatrix() const
	{
		return InvertProjectionMatrix( ComputeProjectionNoAAMatrix() );
	}

	// @return in radians (horizontal,vertical)
	const FVector2D ComputeHalfFieldOfViewPerAxis() const
	{
		if(IsPerspectiveProjection())
		{
			const FMatrix ClipToViewNoAA = ComputeInvProjectionNoAAMatrix();

			FVector VCenter = FVector(ClipToViewNoAA.TransformPosition(FVector(0.0, 0.0, 0.0)));
			FVector VUp = FVector(ClipToViewNoAA.TransformPosition(FVector(0.0, 1.0, 0.0)));
			FVector VRight = FVector(ClipToViewNoAA.TransformPosition(FVector(1.0, 0.0, 0.0)));

			VCenter.Normalize();
			VUp.Normalize();
			VRight.Normalize();

			using ResultType = decltype(FVector2D::X);
			return FVector2D((ResultType)FMath::Acos(VCenter | VRight), (ResultType)FMath::Acos(VCenter | VUp));
		}
		return FVector2D::Zero();
	}

	FMatrix::FReal ComputeNearPlane() const
	{
		return ( ViewToClip.M[3][3] - ViewToClip.M[3][2] ) / ( ViewToClip.M[2][2] - ViewToClip.M[2][3] );
	}

	FMatrix::FReal ComputeOrthoFarPlane() const
	{
		if(!IsPerspectiveProjection())
		{
			return ComputeNearPlane() - ClipToView.M[2][2];
		}
		return 0.0;
	}

	void ApplyWorldOffset(const FVector& InOffset)
	{
		ViewOrigin+= InOffset;
		PreViewTranslation-= InOffset;
	
		WorldToView.SetOrigin(WorldToView.GetOrigin() + WorldToView.TransformVector(-InOffset));
		ViewToWorld.SetOrigin(ViewOrigin);
		RecomputeDerivedMatrices();
	}

	FVector2f GetOrthoDimensions() const
	{
		if (!IsPerspectiveProjection())
		{
			return  FVector2f(static_cast<float>(ClipToView.M[0][0]) * 2.0f, static_cast<float>(ClipToView.M[1][1]) * 2.0f);
		}
		return FVector2f::ZeroVector;
	}

	// @return in radians (horizontal,vertical)
	FVector2f GetFirstPersonHalfFieldOfViewPerAxis() const
	{
		if (IsPerspectiveProjection())
		{
			const FVector4f FirstPersonTandAndInvTanHalfFOV = GetFirstPersonTanAndInvTanHalfFOV();
			const FVector2f FirstPersonHalfFOV = FVector2f(FMath::Atan(FirstPersonTandAndInvTanHalfFOV.X), FMath::Atan(FirstPersonTandAndInvTanHalfFOV.Y));
			return FirstPersonHalfFOV;
		}
		return FVector2f::Zero();
	}

	FVector4f GetFirstPersonTanAndInvTanHalfFOV() const
	{
		// No concept of FOV for orthographic projection so only return perspective related values or 1.0f
		if (IsPerspectiveProjection())
		{
			const FVector4f SceneTanAndInvTanHalfFOV = GetTanAndInvTanHalfFOV();
			const float FOVCorrectionFactor = FirstPersonParams.bUseParameters ? FirstPersonParams.FOVCorrectionFactor : 1.0f;
			// FOVCorrectionFactor = SceneTanHalfFOV / FirstPersonTanHalfFov -> FirstPersonTanHalfFov = SceneTanHalfFOV / FOVCorrectionFactor
			const FVector4f FirstPersonTanAndInvTanHalfFOV = FVector4f(
				SceneTanAndInvTanHalfFOV.X / FOVCorrectionFactor,
				SceneTanAndInvTanHalfFOV.Y / FOVCorrectionFactor,
				SceneTanAndInvTanHalfFOV.Z * FOVCorrectionFactor,
				SceneTanAndInvTanHalfFOV.W * FOVCorrectionFactor);
			return FirstPersonTanAndInvTanHalfFOV;
		}
		return FVector4f(1.0f, 1.0f, 1.0f, 1.0f);
	}

private:
	inline void RecomputeDerivedMatrices()
	{
		// Compute the view projection matrix and its inverse.
		WorldToClip = GetWorldToView() * GetViewToClip();
		ClipToWorld = GetClipToView() * GetViewToWorld();

		// Compute a transform from view origin centered world-space to clip space.
		TranslatedWorldToClip = GetTranslatedViewMatrix() * GetViewToClip();
		ClipToTranslatedWorld = GetClipToView() * GetInvTranslatedViewMatrix();
	}

	static const FMatrix InvertProjectionMatrix( const FMatrix& M )
	{
		if( M.M[1][0] == 0.0f &&
			M.M[3][0] == 0.0f &&
			M.M[0][1] == 0.0f &&
			M.M[3][1] == 0.0f &&
			M.M[0][2] == 0.0f &&
			M.M[1][2] == 0.0f &&
			M.M[0][3] == 0.0f &&
			M.M[1][3] == 0.0f &&
			M.M[2][3] == 1.0f &&
			M.M[3][3] == 0.0f )
		{
			// Solve the common case directly with very high precision.
			/*
			M = 
			| a | 0 | 0 | 0 |
			| 0 | b | 0 | 0 |
			| s | t | c | 1 |
			| 0 | 0 | d | 0 |
			*/

			double a = M.M[0][0];
			double b = M.M[1][1];
			double c = M.M[2][2];
			double d = M.M[3][2];
			double s = M.M[2][0];
			double t = M.M[2][1];

			return FMatrix(
				FPlane( 1.0 / a, 0.0f, 0.0f, 0.0f ),
				FPlane( 0.0f, 1.0 / b, 0.0f, 0.0f ),
				FPlane( 0.0f, 0.0f, 0.0f, 1.0 / d ),
				FPlane( -s/a, -t/b, 1.0f, -c/d )
			);
		}
		else
		{
			return M.Inverse();
		}
	}
};
