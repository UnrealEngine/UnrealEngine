// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuT/NodeImageFormatPrivate.h"
#include "HAL/PlatformMath.h"
#include "Misc/AssertionMacros.h"
#include "MuR/Image.h"
#include "MuR/MutableMath.h"
#include "MuR/MutableTrace.h"
#include "MuR/Operations.h"
#include "MuR/Ptr.h"
#include "MuR/RefCounted.h"
#include "MuT/AST.h"
#include "MuT/ASTOpConditional.h"
#include "MuT/ASTOpConstantBool.h"
#include "MuT/ASTOpImageCompose.h"
#include "MuT/ASTOpImageMipmap.h"
#include "MuT/ASTOpImageLayer.h"
#include "MuT/ASTOpImageLayerColor.h"
#include "MuT/ASTOpImageMultiLayer.h"
#include "MuT/ASTOpImagePatch.h"
#include "MuT/ASTOpImagePixelFormat.h"
#include "MuT/ASTOpImageMakeGrowMap.h"
#include "MuT/ASTOpImageSwizzle.h"
#include "MuT/ASTOpImageTransform.h"
#include "MuT/ASTOpImageRasterMesh.h"
#include "MuT/ASTOpImageResize.h"
#include "MuT/ASTOpMeshMorph.h"
#include "MuT/ASTOpMeshAddTags.h"
#include "MuT/ASTOpSwitch.h"
#include "MuT/CodeOptimiser.h"
#include "MuT/Table.h"


namespace mu
{

    //---------------------------------------------------------------------------------------------
    //---------------------------------------------------------------------------------------------
    //---------------------------------------------------------------------------------------------
    bool SemanticOptimiserAST(
		ASTOpList& Roots,
		const FModelOptimizationOptions& OptimisationOptions,
		int32 Pass
	)
    {
        MUTABLE_CPUPROFILER_SCOPE(SemanticOptimiserAST);

        bool bModified = false;

        // TODO: isn't top down better suited?
        ASTOp::Traverse_BottomUp_Unique( Roots, [&](Ptr<ASTOp>& CurrentOp)
        {
            Ptr<ASTOp> OptimizedOp = CurrentOp->OptimiseSemantic(OptimisationOptions, Pass);

            // If the returned value is null it means no change.
            if (OptimizedOp && OptimizedOp !=CurrentOp)
            {
				bModified = true;
                ASTOp::Replace(CurrentOp, OptimizedOp);

				// Check if we are replacing one of the root operations and update the parameter array.
				for (int32 RootIndex=0; RootIndex<Roots.Num(); ++RootIndex)
				{
					if (Roots[RootIndex]== CurrentOp)
					{
						Roots[RootIndex] = OptimizedOp;
					}
				}
            }
        });

        return bModified;
    }


    //---------------------------------------------------------------------------------------------
    Ptr<ASTOp> ASTOpFixed::OptimiseSemantic( const FModelOptimizationOptions& options, int32 Pass) const
    {
        Ptr<ASTOp> at;

        EOpType type = GetOpType();
        switch ( type )
        {

        case EOpType::BO_NOT:
        {
			Ptr<ASTOp> sourceAt = children[op.args.BoolNot.source].child();
            if  ( sourceAt->GetOpType() == EOpType::BO_CONSTANT )
            {
                Ptr<ASTOpConstantBool> newAt = new ASTOpConstantBool();
                newAt->value = !newAt->value;
                at=newAt;
            }
            break;
        }

        case EOpType::BO_AND:
        {
            bool changed = false;
			Ptr<ASTOp> aAt = children[op.args.BoolBinary.a].child();
			Ptr<ASTOp> bAt = children[op.args.BoolBinary.b].child();
            if ( !aAt )
            {
                at = bAt;
                changed = true;
            }
            else if ( !bAt )
            {
                at = aAt;
                changed = true;
            }
            else if ( aAt->GetOpType() == EOpType::BO_CONSTANT )
            {
                if (static_cast<const ASTOpConstantBool*>(aAt.get())->value)
                {
                    at = bAt;
                    changed = true;
                }
                else
                {
                    at = aAt;
                    changed = true;
                }
            }
            else if ( bAt->GetOpType() == EOpType::BO_CONSTANT )
            {
                if (static_cast<const ASTOpConstantBool*>(bAt.get())->value)
                {
                    at = aAt;
                    changed = true;
                }
                else
                {
                    at = bAt;
                    changed = true;
                }
            }

            // Common cases of repeated branch in children
            else if ( aAt->GetOpType() == type )
            {
				const ASTOpFixed* typedA = static_cast<const ASTOpFixed*>(aAt.get());
                if ( typedA->children[typedA->op.args.BoolBinary.a].child()==bAt
                     ||
                     typedA->children[typedA->op.args.BoolBinary.b].child()==bAt )
                {
                    at = aAt;
                    changed = true;
                }
            }
            else if ( bAt->GetOpType() == type )
            {
				const ASTOpFixed* typedB = static_cast<const ASTOpFixed*>(bAt.get());
                if ( typedB->children[typedB->op.args.BoolBinary.b].child()==aAt
                     ||
                     typedB->children[typedB->op.args.BoolBinary.b].child()==bAt )
                {
                    at = bAt;
                    changed = true;
                }
            }

            else if (aAt == bAt || *aAt==*bAt)
            {
                at = aAt;
                changed = true;
            }

            // if it became null, it means true (neutral AND argument)
            if (changed && !at)
            {
                Ptr<ASTOpConstantBool> newAt = new ASTOpConstantBool();
                newAt->value = true;
                at = newAt;
            }
            break;
        }

        case EOpType::BO_OR:
        {
            bool changed = false;
			Ptr<ASTOp> aAt = children[op.args.BoolBinary.a].child();
			Ptr<ASTOp> bAt = children[op.args.BoolBinary.b].child();
            if ( !aAt )
            {
                at = bAt;
                changed = true;
            }
            else if ( !bAt )
            {
                at = aAt;
                changed = true;
            }
            else if ( aAt->GetOpType() == EOpType::BO_CONSTANT )
            {
                if (static_cast<const ASTOpConstantBool*>(aAt.get())->value)
                {
                    at = aAt;
                    changed = true;
                }
                else
                {
                    at = bAt;
                    changed = true;
                }
            }
            else if ( bAt->GetOpType() == EOpType::BO_CONSTANT )
            {
                if (static_cast<const ASTOpConstantBool*>(bAt.get())->value)
                {
                    at = bAt;
                    changed = true;
                }
                else
                {
                    at = aAt;
                    changed = true;
                }
            }

            // Common cases of repeated branch in children
            else if ( aAt->GetOpType() == type )
            {
				const ASTOpFixed* typedA = static_cast<const ASTOpFixed*>(aAt.get());
                if ( typedA->children[typedA->op.args.BoolBinary.a].child()==bAt
                     ||
                     typedA->children[typedA->op.args.BoolBinary.b].child()==bAt )
                {
                    at = aAt;
                    changed = true;
                }
            }
            else if ( bAt->GetOpType() == type )
            {
				const ASTOpFixed* typedB = static_cast<const ASTOpFixed*>(bAt.get());
                if ( typedB->children[typedB->op.args.BoolBinary.b].child()==aAt
                     ||
                     typedB->children[typedB->op.args.BoolBinary.b].child()==bAt )
                {
                    at = bAt;
                    changed = true;
                }
            }

            else if (aAt == bAt || *aAt==*bAt)
            {
                at = aAt;
                changed = true;
            }

            // if it became null, it means false (neutral OR argument)
            if (changed && !at)
            {
                Ptr<ASTOpConstantBool> newAt = new ASTOpConstantBool();
                newAt->value = false;
                at = newAt;
            }

            break;
        }

		case EOpType::CO_SWIZZLE:
		{
			// Optimizations that can be applied per-channel
			{
				Ptr<ASTOpFixed> NewAt;

				for (int32 ChannelIndex = 0; ChannelIndex < MUTABLE_OP_MAX_SWIZZLE_CHANNELS; ++ChannelIndex)
				{
					Ptr<ASTOp> Candidate = children[op.args.ColourSwizzle.sources[ChannelIndex]].child();
					if (!Candidate)
					{
						continue;
					}

					switch (Candidate->GetOpType())
					{

						// Swizzle + swizzle = swizzle
					case EOpType::CO_SWIZZLE:
					{
						if (!NewAt)
						{
							NewAt = mu::Clone<ASTOpFixed>(this);
						}
						const ASTOpFixed* TypedCandidate = static_cast<const ASTOpFixed*>(Candidate.get());
						int32 CandidateChannel = op.args.ColourSwizzle.sourceChannels[ChannelIndex];

						NewAt->SetChild(NewAt->op.args.ColourSwizzle.sources[ChannelIndex], TypedCandidate->children[TypedCandidate->op.args.ColourSwizzle.sources[CandidateChannel]]);
						NewAt->op.args.ColourSwizzle.sourceChannels[ChannelIndex] = TypedCandidate->op.args.ColourSwizzle.sourceChannels[CandidateChannel];
						break;
					}

					default:
						break;

					}
				}

				at = NewAt;
			}

			// Not optimized yet?
			if (!at)
			{
				// Optimizations that depend on all channels.
				bool bAllChannelsSameType = true;
				EOpType AllChannelsType = EOpType::NONE;
				for (int32 ChannelIndex = 0; ChannelIndex < MUTABLE_OP_MAX_SWIZZLE_CHANNELS; ++ChannelIndex)
				{
					Ptr<ASTOp> Candidate = children[op.args.ColourSwizzle.sources[ChannelIndex]].child();
					if (!Candidate)
					{
						continue;
					}

					if (ChannelIndex == 0)
					{
						AllChannelsType = Candidate->GetOpType();
					}
					else if (Candidate->GetOpType()!=AllChannelsType)
					{
						bAllChannelsSameType = false;
						break;
					}
				}

				if (bAllChannelsSameType)
				{
					switch (AllChannelsType)
					{
					case EOpType::CO_FROMSCALARS:
					{
						// We can remove the swizzle and replace it with a new FromScalars actually swizzling the inputs.

						Ptr<ASTOpFixed> NewAt = new ASTOpFixed();
						NewAt->op.type = EOpType::CO_FROMSCALARS;

						for (int32 ChannelIndex = 0; ChannelIndex < MUTABLE_OP_MAX_SWIZZLE_CHANNELS; ++ChannelIndex)
						{
							const ASTOp* SelectedSourceGeneric = children[op.args.ColourSwizzle.sources[ChannelIndex]].child().get();
							if (SelectedSourceGeneric)
							{
								const ASTOpFixed* SelectedSource = static_cast<const ASTOpFixed*>(SelectedSourceGeneric);
								int32 SelectedChannel = op.args.ColourSwizzle.sourceChannels[ChannelIndex];
								Ptr<ASTOp> SelectedFloatInput = SelectedSource->children[SelectedSource->op.args.ColourFromScalars.v[SelectedChannel]].child();
								NewAt->SetChild(NewAt->op.args.ColourFromScalars.v[ChannelIndex], SelectedFloatInput);
							}
						}

						at = NewAt;
						break;
					}

					default: break;
					}
				}
			}
			
			break;
		}

        default:
            break;
        }

        return at;
    }


    //---------------------------------------------------------------------------------------------
    //---------------------------------------------------------------------------------------------
    //---------------------------------------------------------------------------------------------
    bool SinkOptimiserAST
    (
            ASTOpList& InRoots,
            const FModelOptimizationOptions& InOptimisationOptions
    )
    {
        MUTABLE_CPUPROFILER_SCOPE(SinkOptimiserAST);

        bool bModified = false;

		FOptimizeSinkContext Context;

        ASTOp::Traverse_TopDown_Unique_Imprecise(InRoots, [&](Ptr<ASTOp>& n)
        {
            auto o = n->OptimiseSink(InOptimisationOptions, Context);
            if (o && n!=o)
            {
				bModified = true;
                ASTOp::Replace(n,o);
            }

            return true;
        });

        return bModified;
    }

    //---------------------------------------------------------------------------------------------
    //---------------------------------------------------------------------------------------------
    //---------------------------------------------------------------------------------------------
    bool SizeOptimiserAST( ASTOpList& roots )
    {
        MUTABLE_CPUPROFILER_SCOPE(SizeOptimiser);

        bool modified = false;

        // TODO: isn't top down better suited?
        ASTOp::Traverse_BottomUp_Unique( roots, [&](Ptr<ASTOp>& n)
        {
            auto o = n->OptimiseSize();
            if (o && o!=n)
            {
                modified = true;
                ASTOp::Replace(n,o);
            }
        });

        return modified;
    }


}
