// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RigidAssetBoneMapping.h"

#include "Algo/LevenshteinDistance.h"
#include "Algo/Reverse.h"
#include "Containers/Set.h"
#include "UObject/Class.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/Char.h"
#include "PhysicsAssetTransferUtils.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "PhysicsEngine/PhysicsConstraintTemplate.h"
#include "PhysicsEngine/SkeletalBodySetup.h"
#include "ReferenceSkeleton.h"

FName FRigidAssetBoneMatch::GetDominantSource() const
{
	return (BlendSource != NAME_None && BlendAlpha > 0.5f) ? BlendSource : Source;
}

bool FRigidAssetBoneMapping::IsValid() const
{
	return SourcePhysicsAsset && SourceMesh && TargetMesh;
}

const FRigidAssetBoneMatch* FRigidAssetBoneMapping::FindByTarget(FName TargetBone) const
{
	return Matches.FindByPredicate([TargetBone](const FRigidAssetBoneMatch& Match)
		{
			return Match.Target == TargetBone;
		});
}

bool FRigidAssetBoneMapping::IsSourceMatched(FName SourceBone) const
{
	return Matches.ContainsByPredicate([SourceBone](const FRigidAssetBoneMatch& Match)
		{
			return Match.Source == SourceBone || Match.BlendSource == SourceBone;
		});
}

FString FRigidAssetBoneMapping::GetReport() const
{
	FString Report;
	for(const FRigidAssetBoneMatch& Match : Matches)
	{
		Report += FString::Printf(TEXT("%s <- %s"), *Match.Target.ToString(), *Match.Source.ToString());
		if(Match.BlendSource != NAME_None)
		{
			Report += FString::Printf(TEXT(" / %s (%.2f)"), *Match.BlendSource.ToString(), Match.BlendAlpha);
		}
		Report += FString::Printf(TEXT(" [%s, %.2f]\n"), *UEnum::GetDisplayValueAsText(Match.Stage).ToString(), Match.Score);
	}

	for(const FName SourceBone : UnmatchedSourceBones)
	{
		Report += FString::Printf(TEXT("unmatched source : %s\n"), *SourceBone.ToString());
	}
	return Report;
}

namespace UE::Chaos::RigidAsset
{
	namespace Private
	{
		enum class EBoneSide : uint8
		{
			None,
			Left,
			Right
		};

		struct FNormalizedBoneName
		{
			FString Key;
			EBoneSide Side = EBoneSide::None;
		};

		bool ContainsToken(const TArray<FString>& Tokens, const FString& Word)
		{
			return Tokens.ContainsByPredicate([&Word](const FString& Token)
				{
					return Token.Equals(Word, ESearchCase::IgnoreCase);
				});
		}

		// split on any non alphanumeric character and on camel case boundaries
		TArray<FString> SplitWords(const FString& Name)
		{
			TArray<FString> Words;
			FString Current;
			for(const TCHAR Char : Name)
			{
				const bool bSeparator = !FChar::IsAlnum(Char);
				const bool bCamelCase = !Current.IsEmpty() && FChar::IsLower(Current[Current.Len() - 1]) && FChar::IsUpper(Char);
				if((bSeparator || bCamelCase) && !Current.IsEmpty())
				{
					Words.Add(MoveTemp(Current));
					Current.Reset();
				}
				if(!bSeparator)
				{
					Current.AppendChar(Char);
				}
			}
			if(!Current.IsEmpty())
			{
				Words.Add(MoveTemp(Current));
			}
			return Words;
		}

		// lower case the word and drop the leading zeros of numbers so that spine_01 and Spine1 end up the same
		FString NormalizeWord(const FString& Word)
		{
			FString Result;
			int32 Index = 0;
			while(Index < Word.Len())
			{
				if(FChar::IsDigit(Word[Index]))
				{
					int32 End = Index;
					while(End < Word.Len() && FChar::IsDigit(Word[End]))
					{
						++End;
					}
					int32 FirstSignificant = Index;
					while(FirstSignificant < End - 1 && Word[FirstSignificant] == TEXT('0'))
					{
						++FirstSignificant;
					}
					Result.Append(Word.Mid(FirstSignificant, End - FirstSignificant));
					Index = End;
				}
				else
				{
					Result.AppendChar(FChar::ToLower(Word[Index]));
					++Index;
				}
			}
			return Result;
		}

		// side tokens can carry an index, like L0 in arm_L0_upperarm
		FString TrimTrailingDigits(const FString& Word)
		{
			int32 End = Word.Len();
			while(End > 0 && FChar::IsDigit(Word[End - 1]))
			{
				--End;
			}
			return Word.Left(End);
		}

		FNormalizedBoneName NormalizeBoneName(FName BoneName, const FRigidAssetBoneMatchSettings& Settings)
		{
			FString Name = BoneName.ToString();

			// remove namespaces (mixamorig:Hips)
			int32 NamespaceEnd = INDEX_NONE;
			if(Name.FindLastChar(TEXT(':'), NamespaceEnd))
			{
				Name.RightChopInline(NamespaceEnd + 1);
			}

			FNormalizedBoneName Result;
			for(const FString& Word : SplitWords(Name))
			{
				if(ContainsToken(Settings.IgnoredTokens, Word))
				{
					continue;
				}
				const FString SideWord = TrimTrailingDigits(Word);
				if(Result.Side == EBoneSide::None && ContainsToken(Settings.LeftTokens, SideWord))
				{
					Result.Side = EBoneSide::Left;
					continue;
				}
				if(Result.Side == EBoneSide::None && ContainsToken(Settings.RightTokens, SideWord))
				{
					Result.Side = EBoneSide::Right;
					continue;
				}
				Result.Key += NormalizeWord(Word);
			}

			if(const FString* Synonym = Settings.Synonyms.Find(Result.Key))
			{
				Result.Key = Synonym->ToLower();
			}
			return Result;
		}

		float GetNameSimilarity(const FString& A, const FString& B)
		{
			const int32 MaxLen = FMath::Max(A.Len(), B.Len());
			if(MaxLen == 0)
			{
				return 0.0f;
			}
			return 1.0f - static_cast<float>(Algo::LevenshteinDistance(A, B)) / static_cast<float>(MaxLen);
		}

		class FBoneMappingBuilder
		{
		public:

			FBoneMappingBuilder(const FRigidAssetBoneMatchSettings& InSettings, const UPhysicsAsset& InSourcePhysicsAsset, const USkeletalMesh& InSourceMesh, const USkeletalMesh& InTargetMesh)
				: Settings(InSettings)
				, SourcePose(InSourceMesh.GetRefSkeleton())
				, TargetPose(InTargetMesh.GetRefSkeleton())
			{
				SourceNames.SetNum(SourcePose.Num());
				for(int32 Bone = 0; Bone < SourcePose.Num(); ++Bone)
				{
					SourceNames[Bone] = NormalizeBoneName(SourcePose.GetBoneName(Bone), Settings);
				}

				TargetNames.SetNum(TargetPose.Num());
				for(int32 Bone = 0; Bone < TargetPose.Num(); ++Bone)
				{
					TargetNames[Bone] = NormalizeBoneName(TargetPose.GetBoneName(Bone), Settings);
				}

				TargetMatches.SetNum(TargetPose.Num());
				SourceToTarget.Init(INDEX_NONE, SourcePose.Num());
				SourceHasBody.Init(false, SourcePose.Num());
				TBitArray<> IsPhysicsBone(false, SourcePose.Num());

				for(const USkeletalBodySetup* Body : InSourcePhysicsAsset.SkeletalBodySetups)
				{
					const int32 Bone = Body ? SourcePose.FindBone(Body->BoneName) : INDEX_NONE;
					if(Bone != INDEX_NONE)
					{
						SourceHasBody[Bone] = true;
						IsPhysicsBone[Bone] = true;
					}
					else if(Body)
					{
						// the source mesh does not match the physics asset, these bodies can never be matched
						MissingSourceBodyBones.Add(Body->BoneName);
					}
				}

				for(const UPhysicsConstraintTemplate* Constraint : InSourcePhysicsAsset.ConstraintSetup)
				{
					if(!Constraint)
					{
						continue;
					}
					for(const FName BoneName : { Constraint->DefaultInstance.ConstraintBone1, Constraint->DefaultInstance.ConstraintBone2 })
					{
						const int32 Bone = SourcePose.FindBone(BoneName);
						if(Bone != INDEX_NONE)
						{
							IsPhysicsBone[Bone] = true;
						}
					}
				}

				for(int32 Bone = 0; Bone < SourcePose.Num(); ++Bone)
				{
					if(IsPhysicsBone[Bone] || !Settings.bOnlyPhysicsBones)
					{
						CandidateSourceBones.Add(Bone);
					}
					if(IsPhysicsBone[Bone])
					{
						PhysicsSourceBones.Add(Bone);
					}
				}
			}

			void Run()
			{
				MatchOverrides();
				if(Settings.bMatchExactName)
				{
					MatchExactNames();
				}
				if(Settings.bMatchNormalizedName)
				{
					MatchNormalizedNames();
				}
				if(Settings.bMatchScored)
				{
					MatchScored();
				}
				if(Settings.bMatchChains)
				{
					MatchChains();
				}
			}

			void Fill(FRigidAssetBoneMapping& OutMapping) const
			{
				for(int32 Target = 0; Target < TargetMatches.Num(); ++Target)
				{
					const FTargetMatch& TargetMatch = TargetMatches[Target];
					if(TargetMatch.Source == INDEX_NONE)
					{
						continue;
					}

					FRigidAssetBoneMatch& Match = OutMapping.Matches.AddDefaulted_GetRef();
					Match.Target = TargetPose.GetBoneName(Target);
					Match.Source = SourcePose.GetBoneName(TargetMatch.Source);
					Match.BlendSource = (TargetMatch.BlendSource != INDEX_NONE) ? SourcePose.GetBoneName(TargetMatch.BlendSource) : NAME_None;
					Match.BlendAlpha = TargetMatch.BlendAlpha;
					Match.ChainRatio = TargetMatch.ChainRatio;
					Match.Stage = TargetMatch.Stage;
					Match.Score = TargetMatch.Score;
				}

				for(const int32 Source : PhysicsSourceBones)
				{
					const FName SourceName = SourcePose.GetBoneName(Source);
					if(!OutMapping.IsSourceMatched(SourceName))
					{
						OutMapping.UnmatchedSourceBones.Add(SourceName);
					}
				}
				OutMapping.UnmatchedSourceBones.Append(MissingSourceBodyBones);
			}

		private:

			struct FTargetMatch
			{
				int32 Source = INDEX_NONE;
				int32 BlendSource = INDEX_NONE;
				float BlendAlpha = 0.0f;
				float ChainRatio = 1.0f;
				ERigidAssetBoneMatchStage Stage = ERigidAssetBoneMatchStage::Override;
				float Score = 1.0f;
			};

			bool IsSourceFree(int32 Source) const
			{
				return SourceToTarget[Source] == INDEX_NONE;
			}

			bool IsTargetFree(int32 Target) const
			{
				return TargetMatches[Target].Source == INDEX_NONE;
			}

			void Assign(int32 Target, int32 Source, ERigidAssetBoneMatchStage Stage, float Score)
			{
				TargetMatches[Target] = FTargetMatch{ .Source = Source, .Stage = Stage, .Score = Score };
				if(SourceToTarget[Source] == INDEX_NONE)
				{
					SourceToTarget[Source] = Target;
				}
			}

			void MatchOverrides()
			{
				for(const TPair<FName, FName>& Override : Settings.Overrides)
				{
					const int32 Target = TargetPose.FindBone(Override.Key);
					const int32 Source = SourcePose.FindBone(Override.Value);
					if(Target != INDEX_NONE && Source != INDEX_NONE)
					{
						Assign(Target, Source, ERigidAssetBoneMatchStage::Override, 1.0f);
					}
				}
			}

			void MatchExactNames()
			{
				for(const int32 Source : CandidateSourceBones)
				{
					if(!IsSourceFree(Source))
					{
						continue;
					}
					const int32 Target = TargetPose.FindBone(SourcePose.GetBoneName(Source));
					if(Target != INDEX_NONE && IsTargetFree(Target))
					{
						Assign(Target, Source, ERigidAssetBoneMatchStage::ExactName, 1.0f);
					}
				}
			}

			void MatchNormalizedNames()
			{
				TMultiMap<FString, int32> TargetsByKey;
				for(int32 Target = 0; Target < TargetPose.Num(); ++Target)
				{
					if(IsTargetFree(Target) && !TargetNames[Target].Key.IsEmpty())
					{
						TargetsByKey.Add(TargetNames[Target].Key, Target);
					}
				}

				TArray<int32> Candidates;
				for(const int32 Source : CandidateSourceBones)
				{
					const FNormalizedBoneName& SourceName = SourceNames[Source];
					if(!IsSourceFree(Source) || SourceName.Key.IsEmpty())
					{
						continue;
					}

					Candidates.Reset();
					TargetsByKey.MultiFind(SourceName.Key, Candidates);

					// several targets can normalize to the same name, let's pick the closest one in the ref pose
					int32 BestTarget = INDEX_NONE;
					double BestDistance = TNumericLimits<double>::Max();
					for(const int32 Target : Candidates)
					{
						if(!IsTargetFree(Target) || TargetNames[Target].Side != SourceName.Side)
						{
							continue;
						}
						const double Distance = FVector::DistSquared(SourcePose.GetNormalizedPosition(Source), TargetPose.GetNormalizedPosition(Target));
						if(Distance < BestDistance)
						{
							BestDistance = Distance;
							BestTarget = Target;
						}
					}

					if(BestTarget != INDEX_NONE)
					{
						Assign(BestTarget, Source, ERigidAssetBoneMatchStage::NormalizedName, 1.0f);
					}
				}
			}

			int32 FindMatchedAncestorTarget(int32 Source) const
			{
				for(int32 Parent = SourcePose.GetParent(Source); Parent != INDEX_NONE; Parent = SourcePose.GetParent(Parent))
				{
					if(SourceToTarget[Parent] != INDEX_NONE)
					{
						return SourceToTarget[Parent];
					}
				}
				return INDEX_NONE;
			}

			// an ancestor that had candidates at the start of the round may change the hierarchy score once matched
			bool HasPendingAncestor(int32 Source, const TSet<int32>& SourcesWithCandidates) const
			{
				for(int32 Parent = SourcePose.GetParent(Source); Parent != INDEX_NONE; Parent = SourcePose.GetParent(Parent))
				{
					if(SourcesWithCandidates.Contains(Parent))
					{
						return true;
					}
				}
				return false;
			}

			void MatchScored()
			{
				const float TotalWeight = Settings.NameWeight + Settings.PositionWeight + Settings.HierarchyWeight;
				if(TotalWeight <= UE_SMALL_NUMBER)
				{
					return;
				}

				struct FCandidate
				{
					float Score;
					int32 Source;
					int32 Target;
				};
				TArray<FCandidate> Candidates;
				TSet<int32> SourcesWithCandidates;

				// the hierarchy score depends on the matched ancestors, so we match in rounds
				// and a bone waits for its ancestors that may still be matched before being matched itself
				bool bAssigned = true;
				while(bAssigned)
				{
					Candidates.Reset();
					SourcesWithCandidates.Reset();

					for(const int32 Source : CandidateSourceBones)
					{
						if(!IsSourceFree(Source))
						{
							continue;
						}

						const FNormalizedBoneName& SourceName = SourceNames[Source];
						const FVector SourcePosition = SourcePose.GetNormalizedPosition(Source);
						const int32 AncestorTarget = FindMatchedAncestorTarget(Source);

						for(int32 Target = 0; Target < TargetPose.Num(); ++Target)
						{
							// never match bones from opposite sides, a bone without a side can still match a sided one
							const EBoneSide TargetSide = TargetNames[Target].Side;
							const bool bOppositeSides = SourceName.Side != EBoneSide::None && TargetSide != EBoneSide::None && TargetSide != SourceName.Side;
							if(!IsTargetFree(Target) || bOppositeSides)
							{
								continue;
							}

							const float NameScore = GetNameSimilarity(SourceName.Key, TargetNames[Target].Key);
							const double Distance = FVector::Distance(SourcePosition, TargetPose.GetNormalizedPosition(Target));
							const float PositionScore = 1.0f - static_cast<float>(FMath::Clamp(Distance / Settings.PositionTolerance, 0.0, 1.0));

							// neutral when there is no matched ancestor to compare with
							float HierarchyScore = 0.5f;
							if(AncestorTarget != INDEX_NONE)
							{
								HierarchyScore = TargetPose.IsAncestorOf(AncestorTarget, Target) ? 1.0f : 0.0f;
							}

							const float Score = (NameScore * Settings.NameWeight + PositionScore * Settings.PositionWeight + HierarchyScore * Settings.HierarchyWeight) / TotalWeight;
							if(Score >= Settings.MinScore)
							{
								Candidates.Add({ Score, Source, Target });
								SourcesWithCandidates.Add(Source);
							}
						}
					}

					Candidates.Sort([](const FCandidate& A, const FCandidate& B)
						{
							return A.Score > B.Score;
						});

					bAssigned = false;
					for(const FCandidate& Candidate : Candidates)
					{
						if(IsSourceFree(Candidate.Source) && IsTargetFree(Candidate.Target) && !HasPendingAncestor(Candidate.Source, SourcesWithCandidates))
						{
							Assign(Candidate.Target, Candidate.Source, ERigidAssetBoneMatchStage::Scored, Candidate.Score);
							bAssigned = true;
						}
					}
				}
			}

			/**
			* A chain is a run of source bodies where each body has a single child body
			* it is resampled onto the target bones between the target of its first bone and the target of the bone that follows it,
			* so that a 3 bones spine can drive a 5 bones spine
			*/
			void MatchChains()
			{
				TArray<int32> PhysicsParent;
				PhysicsParent.Init(INDEX_NONE, SourcePose.Num());
				TArray<TArray<int32>> PhysicsChildren;
				PhysicsChildren.SetNum(SourcePose.Num());

				for(int32 Bone = 0; Bone < SourcePose.Num(); ++Bone)
				{
					if(!SourceHasBody[Bone])
					{
						continue;
					}
					for(int32 Parent = SourcePose.GetParent(Bone); Parent != INDEX_NONE; Parent = SourcePose.GetParent(Parent))
					{
						if(SourceHasBody[Parent])
						{
							PhysicsParent[Bone] = Parent;
							PhysicsChildren[Parent].Add(Bone);
							break;
						}
					}
				}

				for(int32 Bone = 0; Bone < SourcePose.Num(); ++Bone)
				{
					if(!SourceHasBody[Bone])
					{
						continue;
					}
					const int32 Parent = PhysicsParent[Bone];
					const bool bStartsChain = (Parent == INDEX_NONE) || (PhysicsChildren[Parent].Num() != 1);
					if(!bStartsChain)
					{
						continue;
					}

					TArray<int32> Chain = { Bone };
					while(PhysicsChildren[Chain.Last()].Num() == 1)
					{
						Chain.Add(PhysicsChildren[Chain.Last()][0]);
					}
					ResampleChain(Chain, Parent, PhysicsChildren[Chain.Last()]);
				}
			}

			// arc length at the start of each bone, with the end of the last bone as the last entry
			static TArray<double> GetArcLengths(const Transfer::FSkeletonPose& Pose, const TArray<int32>& Bones, int32 EndBone)
			{
				TArray<double> Lengths = { 0.0 };
				for(int32 Index = 1; Index < Bones.Num(); ++Index)
				{
					Lengths.Add(Lengths.Last() + FVector::Distance(Pose.GetPosition(Bones[Index - 1]), Pose.GetPosition(Bones[Index])));
				}

				double LastLength = 0.0;
				if(EndBone != INDEX_NONE)
				{
					LastLength = FVector::Distance(Pose.GetPosition(Bones.Last()), Pose.GetPosition(EndBone));
				}
				else
				{
					LastLength = Pose.GetBoneLength(Bones.Last());
				}
				if(LastLength <= UE_KINDA_SMALL_NUMBER)
				{
					// leaf bone, reuse the average bone length
					LastLength = (Bones.Num() > 1) ? Lengths.Last() / (Bones.Num() - 1) : 1.0;
				}
				Lengths.Add(Lengths.Last() + LastLength);

				// all the bones are at the same position, let's space them evenly
				if(Lengths.Last() <= UE_KINDA_SMALL_NUMBER)
				{
					for(int32 Index = 0; Index < Lengths.Num(); ++Index)
					{
						Lengths[Index] = static_cast<double>(Index);
					}
				}
				return Lengths;
			}

			// center of each bone as a fraction of the chain length
			static TArray<double> GetCenterFractions(const TArray<double>& ArcLengths)
			{
				TArray<double> Centers;
				const double Total = FMath::Max(ArcLengths.Last(), UE_KINDA_SMALL_NUMBER);
				for(int32 Index = 0; Index + 1 < ArcLengths.Num(); ++Index)
				{
					Centers.Add(0.5 * (ArcLengths[Index] + ArcLengths[Index + 1]) / Total);
				}
				return Centers;
			}

			void ResampleChain(TArray<int32> SourceChain, int32 SourceParent, const TArray<int32>& SourceChildren)
			{
				// anchor the chain on the target of its parent body when we can,
				// as the first chain bone may have been matched to the wrong bone (spine_01 matched to Spine1 rather than Spine)
				const int32 ParentTarget = (SourceParent != INDEX_NONE) ? SourceToTarget[SourceParent] : INDEX_NONE;
				const int32 FirstTarget = SourceToTarget[SourceChain[0]];
				const int32 StartAnchor = (ParentTarget != INDEX_NONE) ? ParentTarget : FirstTarget;
				if(StartAnchor == INDEX_NONE)
				{
					return;
				}

				// find what bounds the chain at its end, on both skeletons
				// a single child body is left out of the chain, a branch is bounded by the closest common ancestor of the branch targets
				int32 SourceEnd = INDEX_NONE;
				int32 TargetEnd = INDEX_NONE;
				int32 TargetBranch = INDEX_NONE;
				for(const int32 Child : SourceChildren)
				{
					const int32 ChildTarget = SourceToTarget[Child];
					if(ChildTarget == INDEX_NONE || !TargetPose.IsAncestorOf(StartAnchor, ChildTarget))
					{
						continue;
					}
					if(SourceChildren.Num() == 1)
					{
						SourceEnd = Child;
						TargetEnd = ChildTarget;
					}
					else
					{
						TargetBranch = (TargetBranch == INDEX_NONE) ? ChildTarget : FindCommonAncestor(TargetBranch, ChildTarget);
					}
				}

				// a matched last bone (head, tail tip...) bounds the chain instead of being resampled
				if(SourceEnd == INDEX_NONE && TargetBranch == INDEX_NONE && SourceChain.Num() > 1)
				{
					const int32 LastTarget = SourceToTarget[SourceChain.Last()];
					if(LastTarget != INDEX_NONE && TargetPose.IsAncestorOf(StartAnchor, LastTarget))
					{
						SourceEnd = SourceChain.Pop();
						TargetEnd = LastTarget;
					}
				}

				TArray<int32> TargetChain;
				if(TargetEnd != INDEX_NONE)
				{
					for(int32 Bone = TargetPose.GetParent(TargetEnd); Bone != StartAnchor; Bone = TargetPose.GetParent(Bone))
					{
						TargetChain.Add(Bone);
					}
					// the parent anchor is outside of the chain, the first bone anchor is the first chain bone
					if(StartAnchor == FirstTarget)
					{
						TargetChain.Add(FirstTarget);
					}
					Algo::Reverse(TargetChain);
				}
				else if(TargetBranch != INDEX_NONE)
				{
					// the branching bone is the last bone of the chain
					for(int32 Bone = TargetBranch; Bone != INDEX_NONE && Bone != StartAnchor; Bone = TargetPose.GetParent(Bone))
					{
						TargetChain.Add(Bone);
					}
					if(StartAnchor == FirstTarget)
					{
						TargetChain.Add(FirstTarget);
					}
					Algo::Reverse(TargetChain);
				}
				else if(FirstTarget != INDEX_NONE)
				{
					// open ended chain (unmatched tail tip), follow the target bones until they branch out
					TargetChain.Add(FirstTarget);
					while(TargetPose.GetChildren(TargetChain.Last()).Num() == 1)
					{
						TargetChain.Add(TargetPose.GetChildren(TargetChain.Last())[0]);
					}
				}

				if(TargetChain.IsEmpty())
				{
					return;
				}

				// make sure we do not steal target bones matched to bones outside of this chain,
				// target bones set by the user are kept as they are and the rest of the chain is resampled around them
				for(const int32 Target : TargetChain)
				{
					const FTargetMatch& Existing = TargetMatches[Target];
					if(Existing.Source != INDEX_NONE && Existing.Stage != ERigidAssetBoneMatchStage::Override && !SourceChain.Contains(Existing.Source))
					{
						return;
					}
				}

				if(TargetChain.Num() == SourceChain.Num())
				{
					for(int32 Index = 0; Index < TargetChain.Num(); ++Index)
					{
						FTargetMatch& Existing = TargetMatches[TargetChain[Index]];
						if(!IsOverride(TargetChain[Index]) && Existing.Source != SourceChain[Index])
						{
							Existing = FTargetMatch{ .Source = SourceChain[Index], .Stage = ERigidAssetBoneMatchStage::Chain };
						}
					}
					UpdateSourceToTarget(SourceChain, TargetChain);
					return;
				}

				const TArray<double> SourceCenters = GetCenterFractions(GetArcLengths(SourcePose, SourceChain, SourceEnd));
				const TArray<double> TargetCenters = GetCenterFractions(GetArcLengths(TargetPose, TargetChain, TargetEnd));
				const float ChainRatio = static_cast<float>(SourceChain.Num()) / static_cast<float>(TargetChain.Num());

				for(int32 Index = 0; Index < TargetChain.Num(); ++Index)
				{
					const double Center = TargetCenters[Index];

					FTargetMatch Match;
					Match.Stage = ERigidAssetBoneMatchStage::Chain;
					Match.ChainRatio = ChainRatio;

					if(Center <= SourceCenters[0])
					{
						Match.Source = SourceChain[0];
					}
					else if(Center >= SourceCenters.Last())
					{
						Match.Source = SourceChain.Last();
					}
					else
					{
						int32 Segment = 0;
						while(Center >= SourceCenters[Segment + 1])
						{
							++Segment;
						}
						Match.Source = SourceChain[Segment];
						const float BlendAlpha = static_cast<float>((Center - SourceCenters[Segment]) / (SourceCenters[Segment + 1] - SourceCenters[Segment]));
						if(BlendAlpha > UE_KINDA_SMALL_NUMBER)
						{
							Match.BlendSource = SourceChain[Segment + 1];
							Match.BlendAlpha = BlendAlpha;
						}
					}

					if(!IsOverride(TargetChain[Index]))
					{
						TargetMatches[TargetChain[Index]] = Match;
					}
				}
				UpdateSourceToTarget(SourceChain, TargetChain);
			}

			bool IsOverride(int32 Target) const
			{
				return TargetMatches[Target].Source != INDEX_NONE && TargetMatches[Target].Stage == ERigidAssetBoneMatchStage::Override;
			}

			// later chains anchor on SourceToTarget, so it has to follow the resampled matches
			void UpdateSourceToTarget(const TArray<int32>& SourceChain, const TArray<int32>& TargetChain)
			{
				// a source overridden by the user onto a target outside of the chain keeps that target,
				// any other match is replaced by the resampled one
				TArray<int32> SourcesToUpdate;
				for(const int32 Source : SourceChain)
				{
					const int32 Current = SourceToTarget[Source];
					const bool bOverriddenOutside = Current != INDEX_NONE && !TargetChain.Contains(Current) && TargetMatches[Current].Source == Source && IsOverride(Current);
					if(!bOverriddenOutside)
					{
						SourceToTarget[Source] = INDEX_NONE;
						SourcesToUpdate.Add(Source);
					}
				}

				// a source maps to the deepest target it drives the most, so that the chains below it can anchor on it
				for(const int32 Target : TargetChain)
				{
					const FTargetMatch& Match = TargetMatches[Target];
					const int32 Dominant = (Match.BlendSource != INDEX_NONE && Match.BlendAlpha > 0.5f) ? Match.BlendSource : Match.Source;
					if(SourcesToUpdate.Contains(Dominant))
					{
						SourceToTarget[Dominant] = Target;
					}
				}

				// sources that never dominate fall back to the first target they contribute to
				for(const int32 Target : TargetChain)
				{
					const FTargetMatch& Match = TargetMatches[Target];
					for(const int32 Source : { Match.Source, Match.BlendSource })
					{
						if(Source != INDEX_NONE && SourcesToUpdate.Contains(Source) && SourceToTarget[Source] == INDEX_NONE)
						{
							SourceToTarget[Source] = Target;
						}
					}
				}
			}

			// closest common ancestor of two target bones, a bone counting as its own ancestor
			int32 FindCommonAncestor(int32 BoneA, int32 BoneB) const
			{
				TSet<int32> AncestorsA;
				for(int32 Bone = BoneA; Bone != INDEX_NONE; Bone = TargetPose.GetParent(Bone))
				{
					AncestorsA.Add(Bone);
				}
				for(int32 Bone = BoneB; Bone != INDEX_NONE; Bone = TargetPose.GetParent(Bone))
				{
					if(AncestorsA.Contains(Bone))
					{
						return Bone;
					}
				}
				return INDEX_NONE;
			}

			const FRigidAssetBoneMatchSettings& Settings;
			Transfer::FSkeletonPose SourcePose;
			Transfer::FSkeletonPose TargetPose;
			TArray<FNormalizedBoneName> SourceNames;
			TArray<FNormalizedBoneName> TargetNames;
			TArray<int32> CandidateSourceBones;
			TArray<int32> PhysicsSourceBones;
			TArray<FName> MissingSourceBodyBones;
			TBitArray<> SourceHasBody;
			TArray<FTargetMatch> TargetMatches;
			TArray<int32> SourceToTarget;
		};
	}

	FRigidAssetBoneMapping BuildBoneMapping(const FRigidAssetBoneMatchSettings& Settings, UPhysicsAsset* SourcePhysicsAsset, USkeletalMesh* SourceMesh, USkeletalMesh* TargetMesh)
	{
		FRigidAssetBoneMapping Mapping;
		Mapping.SourcePhysicsAsset = SourcePhysicsAsset;
		Mapping.SourceMesh = SourceMesh;
		Mapping.TargetMesh = TargetMesh;

		if(Mapping.IsValid())
		{
			Private::FBoneMappingBuilder Builder(Settings, *SourcePhysicsAsset, *SourceMesh, *TargetMesh);
			Builder.Run();
			Builder.Fill(Mapping);
		}
		return Mapping;
	}
}
