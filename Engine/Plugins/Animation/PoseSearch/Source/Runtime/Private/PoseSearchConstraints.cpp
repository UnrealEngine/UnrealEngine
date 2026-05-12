// Copyright Epic Games, Inc. All Rights Reserved.

#include "PoseSearch/PoseSearchConstraints.h"
#include "PoseSearch/PoseSearchDatabase.h"
#include "PoseSearch/MultiAnimAsset.h"
#include "PoseSearch/PoseSearchInteractionIsland.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "VisualLogger/VisualLogger.h"

namespace UE::PoseSearch
{
	bool FConstraints::GetConstraint(FRole Role, FName SocketName, float& OutDesiredReach, FTransform& OutTransform) const
	{
		for (const FConstraint& Constraint : Constraints)
		{
			if (const FTransform* SocketTransform = Constraint.GetSocketTransform(Role, SocketName))
			{
				OutDesiredReach = Constraint.DesiredReach;
				OutTransform = *SocketTransform;
				return true;
			}
		}

		OutDesiredReach = 0.f;
		OutTransform = FTransform::Identity;
		return false;
	}

	int32 FConstraints::Num() const
	{
		return Constraints.Num();
	}

	const FConstraint* FConstraints::Find(const FConstraint& Constraint) const
	{
		const int32 ConstraintIndex = Constraints.Find(Constraint);
		if (ConstraintIndex != INDEX_NONE)
		{
			return &Constraints[ConstraintIndex];
		}
		return nullptr;
	}

	FConstraint* FConstraints::Find(const FConstraint& Constraint)
	{
		const int32 ConstraintIndex = Constraints.Find(Constraint);
		if (ConstraintIndex != INDEX_NONE)
		{
			return &Constraints[ConstraintIndex];
		}
		return nullptr;
	}

	void FConstraints::ProcessAll(float DeltaTime, const FSearchResult& SearchResult, const FInteractionSearchContext& SearchContext, const FConstraints* SearchContextPreviousConstraints)
	{
		// making sure nobody already called UpdateConstraints or we didn't reset the constraints...
		ensure(Constraints.IsEmpty());

		const UPoseSearchDatabase* Database = SearchResult.Database.Get();
		if (ensure(Database))
		{
			const FSearchIndexAsset* SearchIndexAsset = SearchResult.GetSearchIndexAsset();
			if (ensure(SearchIndexAsset))
			{
				const FPoseSearchDatabaseAnimationAssetBase* DatabaseAnimationAssetBase = Database->GetDatabaseAnimationAsset(SearchIndexAsset->GetSourceAssetIdx());
				if (ensure(DatabaseAnimationAssetBase))
				{
					if (const UMultiAnimAsset* MultiAnimAsset = Cast<UMultiAnimAsset>(DatabaseAnimationAssetBase->GetAnimationAsset()))
					{
						TConstArrayView<FConstraint> PreviousConstraints;
						if (SearchContextPreviousConstraints)
						{
							PreviousConstraints = SearchContextPreviousConstraints->Constraints;
						}

						ProcessAll(MultiAnimAsset, DeltaTime, SearchResult.GetAssetTime(), SearchIndexAsset->IsMirrored(), SearchIndexAsset->GetBlendParameters(), SearchContext.GetAnimContexts(), SearchContext.GetRoles(), PreviousConstraints);
					}
				}
			}
		}
	}

	void FConstraints::ProcessAll(const UMultiAnimAsset* MultiAnimAsset, float DeltaTime, float AssetTime, bool bIsMirrored, const FVector& BlendParameters,
		const TConstArrayView<TObjectPtr<const UObject>> AnimContexts, const TConstArrayView<FRole> Roles, TConstArrayView<FConstraint> PreviousConstraints)
	{
		if (ensure(MultiAnimAsset))
		{
			const int32 NumAnimContexts = AnimContexts.Num();
			if (ensure(NumAnimContexts == Roles.Num()))
			{
				Constraints.Reset();

				FMemMark Mark(FMemStack::Get());

				TArray<bool, TInlineAllocator<NumPreallocatedContraints, TMemStackAllocator<>>> VisitedPreviousConstraints;
				VisitedPreviousConstraints.SetNumZeroed(PreviousConstraints.Num());

				// extracting the contraints for this SearchContext from MultiAnimAsset
				FAnimNotifyContext PreAllocatedNotifyContext;
				for (int32 AnimContextIndex = 0; AnimContextIndex < NumAnimContexts; ++AnimContextIndex)
				{
					const FRole& Role = Roles[AnimContextIndex];
					const UAnimationAsset* Animation = MultiAnimAsset->GetAnimationAsset(Role);

					if (!Animation)
					{
						UE_LOGF(LogPoseSearch, Error, "FConstraints::ProcessAll aborting because of invalid animation asset for Role '%ls' in MultiAnimAsset '%ls'", *Role.ToString(), *MultiAnimAsset->GetName());
						return;
					}

					// initializing FAnimationAssetSampler only for extracting AnimNotifyStates
					FAnimationAssetSampler Sampler(Animation, FTransform::Identity, FVector::ZeroVector, FAnimationAssetSampler::DefaultRootTransformSamplingRate, false, false);
					Sampler.ExtractAnimNotifyEvents(AssetTime, PreAllocatedNotifyContext, [AssetTime, DeltaTime, this, &PreviousConstraints, &VisitedPreviousConstraints](const FAnimNotifyEvent* AnimNotifyEvent)
						{
							if (const UAnimNotifyState_PoseSearchConstraint* ConstraintNotifyState = Cast<const UAnimNotifyState_PoseSearchConstraint>(AnimNotifyEvent->NotifyStateClass))
							{
								// subtracting ConstraintNotifyState->CoolDownTime from the validity of this UAnimNotifyState_PoseSearchConstraint
								const float NotifyEndTime = AnimNotifyEvent->GetEndTriggerTime();
								if (AssetTime <= (NotifyEndTime - ConstraintNotifyState->CoolDownTime))
								{
									FConstraint NewConstraint(ConstraintNotifyState);
									const int32 PreviousConstraintIndex = PreviousConstraints.Find(NewConstraint);
									if (PreviousConstraintIndex != INDEX_NONE)
									{
										VisitedPreviousConstraints[PreviousConstraintIndex] = true;
										const FConstraint& PreviousConstraint = PreviousConstraints[PreviousConstraintIndex];

										// @todo: for now we just ignore conflicting constraints, but we should probably blend PreviousConstraint into NewConstraint :/
										//        perhaps keeping the min or RampUpTime, to make the constraint as following the fastest one to get into full DesiredReach, and the max CoolDownTime to fade off with the slowest rate
										//        not really sure what to do about TranslationWeight and RotationWeight.. maybe slowly blending them to the newer one?
										if (PreviousConstraint.RampUpTime > UE_KINDA_SMALL_NUMBER)
										{
											NewConstraint.DesiredReach = FMath::Min(1.f, PreviousConstraint.DesiredReach + (DeltaTime / PreviousConstraint.RampUpTime));
										}
										else
										{
											NewConstraint.DesiredReach = 1.f;
										}
									}
									else if (NewConstraint.RampUpTime <= UE_KINDA_SMALL_NUMBER)
									{
										NewConstraint.DesiredReach = 1.f;
									}

									// @todo: for now we also ignore duplicate constraints, and perhaps we should use a similar strategy of blending the constraints
									Constraints.AddUnique(NewConstraint);
								}
							}
							return true;
						});
				}

				// adding remaining unprocessed constraints from PreviousConstraints
				for (int32 PreviousConstraintIndex = 0; PreviousConstraintIndex < PreviousConstraints.Num(); ++PreviousConstraintIndex)
				{
					if (!VisitedPreviousConstraints[PreviousConstraintIndex])
					{
						const FConstraint& PreviousConstraint = PreviousConstraints[PreviousConstraintIndex];
						if (PreviousConstraint.CoolDownTime > UE_KINDA_SMALL_NUMBER)
						{
							const float DesiredReach = PreviousConstraint.DesiredReach - (DeltaTime / PreviousConstraint.CoolDownTime);
							if (DesiredReach > UE_KINDA_SMALL_NUMBER)
							{
								FConstraint& NewConstraint = Constraints.Add_GetRef(PreviousConstraint);
								NewConstraint.DesiredReach = DesiredReach;
							}
						}
					}
				}

				// process all the collected constraints
				if (!Constraints.IsEmpty())
				{
					TArray<FTransform, TInlineAllocator<PreallocatedRolesNum, TMemStackAllocator<>>> ComponentToWorldTransforms;
					TArray<TConstArrayView<FTransform>, TInlineAllocator<PreallocatedRolesNum, TMemStackAllocator<>>> AnimContextsComponentSpaceTransforms;
					TArray<FBoneContainer, TInlineAllocator<PreallocatedRolesNum, TMemStackAllocator<>>> BoneContainers;
					TArray<FCompactPose, TInlineAllocator<PreallocatedRolesNum, TMemStackAllocator<>>> Poses;
					TArray<FCSPose<FCompactPose>, TInlineAllocator<PreallocatedRolesNum, TMemStackAllocator<>>> ComponentSpacePoses;
					TArray<const USkeletalMeshComponent*, TInlineAllocator<PreallocatedRolesNum, TMemStackAllocator<>>> SkeletalMeshComponents;

					ComponentToWorldTransforms.SetNum(NumAnimContexts);
					AnimContextsComponentSpaceTransforms.SetNum(NumAnimContexts);
					BoneContainers.SetNum(NumAnimContexts);
					Poses.SetNum(NumAnimContexts);
					ComponentSpacePoses.SetNum(NumAnimContexts);
					SkeletalMeshComponents.SetNum(NumAnimContexts);

					FRoleToIndex RoleToIndex;
					for (int32 AnimContextIndex = 0; AnimContextIndex < NumAnimContexts; ++AnimContextIndex)
					{
						const UObject* AnimContext = AnimContexts[AnimContextIndex];
						if (ensure(AnimContext))
						{
							const USkeletalMeshComponent* SkeletalMeshComponent = GetContextSkeletalMeshComponent(AnimContext, false);
							if (ensure(SkeletalMeshComponent))
							{
								SkeletalMeshComponents[AnimContextIndex] = SkeletalMeshComponent;

								// @todo: do we need this logic about URO etc? if we're executing this is because we update the mesh, so we probably don't need any interpolation...
								const bool bUROInSync = SkeletalMeshComponent->ShouldUseUpdateRateOptimizations() && SkeletalMeshComponent->AnimUpdateRateParams != nullptr;
								const bool bUsingExternalInterpolation = SkeletalMeshComponent->IsUsingExternalInterpolation();

								const TArray<FTransform>& CachedComponentSpaceTransforms = SkeletalMeshComponent->GetCachedComponentSpaceTransforms();
								const bool bArraySizesMatch = CachedComponentSpaceTransforms.Num() == SkeletalMeshComponent->GetComponentSpaceTransforms().Num();

								ComponentToWorldTransforms[AnimContextIndex] = SkeletalMeshComponent->GetComponentTransform();
								AnimContextsComponentSpaceTransforms[AnimContextIndex] = (bUROInSync || bUsingExternalInterpolation) && bArraySizesMatch ? CachedComponentSpaceTransforms : SkeletalMeshComponent->GetComponentSpaceTransforms();

								// @todo: check FAnimNode_CopyPoseFromMesh::PreUpdate to see how to GetAnimCurves and GetCustomAttributes
								const FRole& Role = Roles[AnimContextIndex];
								RoleToIndex.Add(Role) = AnimContextIndex;

								const UAnimationAsset* Animation = MultiAnimAsset->GetAnimationAsset(Role);
								if (ensure(Animation))
								{
									const FTransform Origin = MultiAnimAsset->GetOrigin(Role);

									FAnimationAssetSampler Sampler(Animation, Origin, BlendParameters, FAnimationAssetSampler::DefaultRootTransformSamplingRate, true, false);
									const FTransform RootTransform = Sampler.ExtractRootTransform(AssetTime);

									// @todo add support for mirroring if needed
									//if (MirrorDataTables.IsValidIndex(ItemIndex) && MirrorDataTables[ItemIndex])
									//{
									//	const FMirrorDataCache MirrorDataCache(MirrorDataTables[ItemIndex]);
									//	AssetRootBoneTransforms[ItemIndex] = MirrorDataCache.MirrorTransform(AssetRootBoneTransforms[ItemIndex]);
									//}

									// array containing the bone index of the root bone (0)
									const USkeleton* Skeleton = Animation->GetSkeleton();
									if (ensure(Skeleton && SkeletalMeshComponent->GetSkeletalMeshAsset()->GetSkeleton() == Skeleton))
									{
										const FReferenceSkeleton& ReferenceSkeleton = Skeleton->GetReferenceSkeleton();

										// @todo: refine this BoneIndices / cache bone containers
										const int32 NumBones = ReferenceSkeleton.GetNum();
										TArray<uint16, TMemStackAllocator<>> BoneIndices;
										BoneIndices.SetNumUninitialized(NumBones);
										for (int32 BoneIndex = 0; BoneIndex < NumBones; ++BoneIndex)
										{
											BoneIndices[BoneIndex] = BoneIndex;
										}

										// extracting the pose, containing only the root bone from the Sampler 
										BoneContainers[AnimContextIndex].InitializeTo(BoneIndices, UE::Anim::FCurveFilterSettings(UE::Anim::ECurveFilterMode::DisallowAll), *Skeleton);
										Poses[AnimContextIndex].SetBoneContainer(&BoneContainers[AnimContextIndex]);
										Sampler.ExtractPose(AssetTime, Poses[AnimContextIndex]);

										// making sure the animation root bone transform is Identity, so we can confuse the root with the root BONE transform and preserve performances!
										FTransform& RootBoneTransform = Poses[AnimContextIndex][FCompactPoseBoneIndex(0)];
										if (!RootBoneTransform.Equals(FTransform::Identity))
										{
											const FVector Pos = RootBoneTransform.GetTranslation();
											const FRotator Rot(RootBoneTransform.GetRotation());
											UE_LOGF(LogPoseSearch, Error, "FConstraints::ProcessAll unsupported non identity root bone in %ls at time %f Pos(%f, %f, %f), Rot(%f, %f, %f)", *Animation->GetName(), AssetTime, Pos.X, Pos.Y, Pos.Z, Rot.Pitch, Rot.Yaw, Rot.Roll);
										}
										RootBoneTransform = Sampler.ExtractRootTransform(AssetTime);
										ComponentSpacePoses[AnimContextIndex].InitPose(Poses[AnimContextIndex]);

#if ENABLE_VISUAL_LOG
										if (FVisualLogger::IsRecording())
										{
											static const TCHAR* LogName = TEXT("PoseSearchInteraction_Constraints");

											for (int32 BoneIndex = 0; BoneIndex < ReferenceSkeleton.GetNum(); ++BoneIndex)
											{
												const int32 ParentBoneIndex = ReferenceSkeleton.GetParentIndex(BoneIndex);
												if (ParentBoneIndex != INDEX_NONE)
												{
													const FVector CurrentBoneWorldLocation = ComponentToWorldTransforms[AnimContextIndex].TransformPosition(AnimContextsComponentSpaceTransforms[AnimContextIndex][BoneIndex].GetTranslation());
													const FVector CurrentParentBoneWorldLocation = ComponentToWorldTransforms[AnimContextIndex].TransformPosition(AnimContextsComponentSpaceTransforms[AnimContextIndex][ParentBoneIndex].GetTranslation());

													const FVector AnimBoneWorldLocation = ComponentSpacePoses[AnimContextIndex].GetComponentSpaceTransform(FCompactPoseBoneIndex(BoneIndex)).GetTranslation();
													const FVector AnimParentBoneWorldLocation = ComponentSpacePoses[AnimContextIndex].GetComponentSpaceTransform(FCompactPoseBoneIndex(ParentBoneIndex)).GetTranslation();

													for (int32 DrawAnimContextIndex = 0; DrawAnimContextIndex < NumAnimContexts; ++DrawAnimContextIndex)
													{
														const UObject* DrawAnimContext = AnimContexts[DrawAnimContextIndex];
														const FColor Color = DrawAnimContext == AnimContext ? FColor::Red : FColor::Blue;

														// current characters poses
														UE_VLOG_SEGMENT(DrawAnimContext, LogName, VeryVerbose, CurrentBoneWorldLocation, CurrentParentBoneWorldLocation, Color, TEXT(""));

														// sampled poses from UAnimationAsset
														UE_VLOG_SEGMENT(DrawAnimContext, LogName, VeryVerbose, AnimBoneWorldLocation, AnimParentBoneWorldLocation, Color, TEXT(""));
													}
												}
											}
										}
#endif //ENABLE_VISUAL_LOG
									}
								}
							}
						}
					}

					for (TConstraints::TIterator ConstraintIt = Constraints.CreateIterator(); ConstraintIt; ++ConstraintIt)
					{
						FConstraint& Constraint = *ConstraintIt;
						const int32* FromSocketRoleIndex = RoleToIndex.Find(Constraint.FromSocketRole);
						const int32* ToSocketRoleIndex = RoleToIndex.Find(Constraint.ToSocketRole);

						if (!FromSocketRoleIndex || !ToSocketRoleIndex)
						{
#if !NO_LOGGING
							if (!FromSocketRoleIndex)
							{
								UE_LOGF(LogPoseSearch, Error, "FConstraints::ProcessAll, Failed to find Role '%ls' used in a PoseSearchConstraint in asset '%ls'", *Constraint.FromSocketRole.ToString(), *MultiAnimAsset->GetName());
							}

							if (!ToSocketRoleIndex)
							{
								UE_LOGF(LogPoseSearch, Error, "FConstraints::ProcessAll, Failed to find Role '%ls' used in a PoseSearchConstraint in asset '%ls'", *Constraint.ToSocketRole.ToString(), *MultiAnimAsset->GetName());
							}
#endif // !NO_LOGGING
							ConstraintIt.RemoveCurrent();
						}
						else
						{
							int32 FromBoneIndex = INDEX_NONE;
							int32 ToBoneIndex = INDEX_NONE;

							FTransform FromSocketLocalTransform(FTransform::Identity);
							FTransform ToSocketLocalTransform(FTransform::Identity);

							if (!SkeletalMeshComponents[*FromSocketRoleIndex]->GetSocketInfoByName(Constraint.FromSocketName, FromSocketLocalTransform, FromBoneIndex))
							{
								FromBoneIndex = SkeletalMeshComponents[*FromSocketRoleIndex]->GetBoneIndex(Constraint.FromSocketName);
							}

							if (!SkeletalMeshComponents[*ToSocketRoleIndex]->GetSocketInfoByName(Constraint.ToSocketName, ToSocketLocalTransform, ToBoneIndex))
							{
								ToBoneIndex = SkeletalMeshComponents[*ToSocketRoleIndex]->GetBoneIndex(Constraint.ToSocketName);
							}

							if (FromBoneIndex == INDEX_NONE || ToBoneIndex == INDEX_NONE)
							{
#if !NO_LOGGING
								if (FromBoneIndex == INDEX_NONE)
								{
									UE_LOGF(LogPoseSearch, Error, "FConstraints::ProcessAll, Failed to find Socket '%ls' from SkeletalMeshComponent '%ls' for Role '%ls'", *Constraint.FromSocketName.ToString(), *GetNameSafe(SkeletalMeshComponents[*FromSocketRoleIndex]), *Constraint.FromSocketRole.ToString());
								}

								if (ToBoneIndex == INDEX_NONE)
								{
									UE_LOGF(LogPoseSearch, Error, "FConstraints::ProcessAll, Failed to find Socket '%ls' from SkeletalMeshComponent '%ls' for Role '%ls'", *Constraint.ToSocketName.ToString(), *GetNameSafe(SkeletalMeshComponents[*ToSocketRoleIndex]), *Constraint.ToSocketRole.ToString());
								}
#endif // !NO_LOGGING
								ConstraintIt.RemoveCurrent();
							}
							else
							{
								const FTransform CurrentFromTransform = FromSocketLocalTransform * (AnimContextsComponentSpaceTransforms[*FromSocketRoleIndex][FromBoneIndex] * ComponentToWorldTransforms[*FromSocketRoleIndex]);
								const FTransform CurrentToTransform = ToSocketLocalTransform * (AnimContextsComponentSpaceTransforms[*ToSocketRoleIndex][ToBoneIndex] * ComponentToWorldTransforms[*ToSocketRoleIndex]);

								const FTransform AnimFromTransform = FromSocketLocalTransform * (ComponentSpacePoses[*FromSocketRoleIndex].GetComponentSpaceTransform(FCompactPoseBoneIndex(FromBoneIndex)));
								const FTransform AnimToTransform = ToSocketLocalTransform * (ComponentSpacePoses[*ToSocketRoleIndex].GetComponentSpaceTransform(FCompactPoseBoneIndex(ToBoneIndex)));

								const FTransform WantedCurrentToTransform = AnimToTransform.GetRelativeTransform(AnimFromTransform) * CurrentFromTransform;
								const FTransform WantedCurrentFromTransform = AnimFromTransform.GetRelativeTransform(AnimToTransform) * CurrentToTransform;

								Constraint.FromSocketTransform.SetTranslation(FMath::Lerp(WantedCurrentFromTransform.GetTranslation(), CurrentFromTransform.GetTranslation(), Constraint.TranslationWeight));
								Constraint.FromSocketTransform.SetRotation(FQuat::Slerp(WantedCurrentFromTransform.GetRotation(), CurrentFromTransform.GetRotation(), Constraint.RotationWeight));
								Constraint.FromSocketTransform.SetScale3D(CurrentFromTransform.GetScale3D());

								Constraint.ToSocketTransform.SetTranslation(FMath::Lerp(WantedCurrentToTransform.GetTranslation(), CurrentToTransform.GetTranslation(), 1.f - Constraint.TranslationWeight));
								Constraint.ToSocketTransform.SetRotation(FQuat::Slerp(WantedCurrentToTransform.GetRotation(), CurrentToTransform.GetRotation(), 1.f - Constraint.RotationWeight));
								Constraint.ToSocketTransform.SetScale3D(CurrentToTransform.GetScale3D());

#if WITH_EDITORONLY_DATA && ENABLE_ANIM_DEBUG && ENABLE_VISUAL_LOG
								if (FVisualLogger::IsRecording())
								{
									static const TCHAR* LogName = TEXT("PoseSearchInteraction_Constraints");

									for (int32 DrawAnimContextIndex = 0; DrawAnimContextIndex < NumAnimContexts; ++DrawAnimContextIndex)
									{
										const UObject* DrawAnimContext = AnimContexts[DrawAnimContextIndex];

										// current characters poses
										UE_VLOG_SEGMENT(DrawAnimContext, LogName, VeryVerbose, CurrentFromTransform.GetTranslation(), CurrentToTransform.GetTranslation(), FColor::Yellow, TEXT(""));

										// sampled poses from UAnimationAsset
										UE_VLOG_SEGMENT(DrawAnimContext, LogName, VeryVerbose, AnimFromTransform.GetTranslation(), AnimToTransform.GetTranslation(), FColor::Yellow, TEXT(""));

										// wanted transforms
										UE_VLOG_SEGMENT(DrawAnimContext, LogName, VeryVerbose, CurrentFromTransform.GetTranslation(), WantedCurrentToTransform.GetTranslation(), FColor::Green, TEXT(""));
										UE_VLOG_SEGMENT(DrawAnimContext, LogName, VeryVerbose, CurrentToTransform.GetTranslation(), WantedCurrentFromTransform.GetTranslation(), FColor::Green, TEXT(""));

										UE_VLOG_SEGMENT(DrawAnimContext, LogName, VeryVerbose, CurrentFromTransform.GetTranslation(), Constraint.FromSocketTransform.GetTranslation(), FColor::Orange, TEXT(""));
										UE_VLOG_SEGMENT(DrawAnimContext, LogName, VeryVerbose, CurrentToTransform.GetTranslation(), Constraint.ToSocketTransform.GetTranslation(), FColor::Orange, TEXT(""));

										const FColor DesiredReachColor = (FLinearColor::Red * (1.f - Constraint.DesiredReach) + FLinearColor::Green * Constraint.DesiredReach).ToFColor(true);
										UE_VLOG_SPHERE(DrawAnimContext, LogName, Display, Constraint.FromSocketTransform.GetTranslation(), 2.f, DesiredReachColor, TEXT(""));
										UE_VLOG_SPHERE(DrawAnimContext, LogName, Display, Constraint.ToSocketTransform.GetTranslation(), 2.f, DesiredReachColor, TEXT(""));
									}
								}
#endif // WITH_EDITORONLY_DATA && ENABLE_ANIM_DEBUG && ENABLE_VISUAL_LOG
							}
						}
					}
				}
			}
		}
	}

} // namespace UE::PoseSearch
