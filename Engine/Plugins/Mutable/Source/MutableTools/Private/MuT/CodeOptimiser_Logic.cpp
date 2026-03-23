// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AssertionMacros.h"
#include "MuR/MutableTrace.h"
#include "MuR/Operations.h"
#include "MuR/Ptr.h"
#include "MuR/RefCounted.h"
#include "MuT/AST.h"
#include "MuT/ASTOpConditional.h"
#include "MuT/ASTOpInstanceAdd.h"
#include "MuT/ASTOpSwitch.h"
#include "MuT/ASTOpMeshMerge.h"
#include "MuT/ASTOpBoolEqualIntConst.h"
#include "MuT/CodeOptimiser.h"


namespace UE::Mutable::Private
{

	bool LocalLogicOptimiserAST(ASTOpList& roots)
    {
        MUTABLE_CPUPROFILER_SCOPE(LocalLogicOptimiserAST);

        bool bModified = false;

        // The separate steps should not be combined into one traversal

		// Unwrap some typical code daisy-chains
        //-----------------------------------------------------------------------------------------
        {
            MUTABLE_CPUPROFILER_SCOPE(ContionalExclusive);
            ASTOp::Traverse_TopDown_Unique_Imprecise(roots, [&](Ptr<ASTOp>& Op)
            {
            	if (Op->IsConditional())
                {
					ASTOpConditional* TopConditional = static_cast<ASTOpConditional*>(Op.get());
                    Ptr<ASTOp> Base = TopConditional->yes.child();
                    if (Base)
                    {
                        bool bEnd = false;
                        while (!bEnd)
                        {
                            bEnd = true;
                        	Base->ForEachChild([&](ASTChild& Child)
                        	{
                        		if (!Child || !Child->IsConditional())
	                            {
		                            return;
	                            }
                        			
		                        ASTOpConditional* BottomConditional = static_cast<ASTOpConditional*>(Child.child().get());

		                        ASTOpList Facts;
		                        Facts.Add(TopConditional->condition.child());
									
		                        Ptr<ASTOp> BottomCondition = BottomConditional->condition.child();
		                        ASTOp::FBoolEvalResult Result = BottomCondition->EvaluateBool( Facts );
                        		
		                        const bool bIsConditionalExclusive = Result == ASTOp::BET_FALSE;
		                        if (bIsConditionalExclusive)
		                        {
			                        if (Base->GetParentCount() == 1)
			                        {
				                        // Directly modify the instruction to skip the impossible child option
				                        Child = BottomConditional->no.child();
			                        }
			                        else
			                        {
				                        // Other parents may not impose the same condition that allows the optimisation.
				                        Ptr<ASTOp> NewBase = UE::Mutable::Private::Clone<ASTOp>(Base);
			                        	ASTOp::Replace(Child.child(), BottomConditional->no.child());
				                        TopConditional->yes = NewBase;
				                        Base = NewBase.get();
			                        }

			                        bModified = true;
			                        bEnd = false;
		                        }
                        	});
                        }
                    }
                }

                return true;
            });
        }


        // See if we can turn conditional chains into switches: all conditions must be integer
        // comparison with the same variable.
        //-----------------------------------------------------------------------------------------
        {
            MUTABLE_CPUPROFILER_SCOPE(ConditionalToSwitch);
            ASTOp::Traverse_TopDown_Unique_Imprecise( roots, [&](Ptr<ASTOp>& n)
            {
                bool bRecurse = true;

				ASTOpConditional* topConditional = nullptr;
				if (n && n->IsConditional())
				{
					topConditional = static_cast<ASTOpConditional*>(n.get());
				}

                if (topConditional && topConditional->condition)
                {
                    if ( topConditional->condition->GetOpType()==EOpType::BO_EQUAL_INT_CONST
                         &&
                         topConditional->no
                         &&
                         topConditional->no->GetOpType()==topConditional->GetOpType()
                         )
                    {
                        Ptr<ASTOpSwitch> switchOp = new ASTOpSwitch();
                        switchOp->Type = GetSwitchForType(GetOpDataType(topConditional->GetOpType()));

						ASTOpBoolEqualIntConst* firstCompare = static_cast<ASTOpBoolEqualIntConst*>(topConditional->condition.child().get());
                        switchOp->Variable = firstCompare->Value.child();

						Ptr<ASTOp> current = n;
                        while(current)
                        {
                            bool bValid = false;

							ASTOpConditional* conditional = nullptr;
							if (current && current->IsConditional())
							{
								conditional = static_cast<ASTOpConditional*>(current.get());
							}

                            if ( conditional
                                 &&
                                 conditional->GetOpType()==topConditional->GetOpType()
                                 &&
                                 conditional->condition
                                 &&
                                 conditional->condition->GetOpType()==EOpType::BO_EQUAL_INT_CONST )
                            {
								ASTOpBoolEqualIntConst* compare = static_cast<ASTOpBoolEqualIntConst*>(conditional->condition.child().get());
                                check(compare);
                                if (compare)
                                {
                                    auto compareValue = compare->Value.child();
                                    check(compare);
                                    if ( compareValue == switchOp->Variable.child() )
                                    {
                                        switchOp->Cases.Emplace( compare->Constant, switchOp, conditional->yes.child() );

                                        current = conditional->no.child();
										bValid = true;
                                    }
                                }
                            }

                            if (!bValid)
                            {
                                switchOp->Default = current;
                                current = nullptr;
                            }
                        }

                        const int MIN_CONDITIONS_TO_CREATE_SWITCH = 3;
                        if (switchOp->Cases.Num()>=MIN_CONDITIONS_TO_CREATE_SWITCH)
                        {
                            ASTOp::Replace(n,switchOp);
                            n = switchOp;
                            bModified = true;
                        }
                    }

                }

                return bRecurse;
            });
        }


        // Float operations up switches, to tidy up the code and reduce its size.
		// TODO?
		/*
        {
            MUTABLE_CPUPROFILER_SCOPE(FloatSwitches);

            ASTOp::Traverse_TopDown_Unique_Imprecise( roots, [&](Ptr<ASTOp>& n)
            {
                bool bRecurse = true;

				ASTOpSwitch* TopSwitch = nullptr;
				if (n && n->IsSwitch())
				{
					TopSwitch = static_cast<ASTOpSwitch*>(n.get());
				}

                if (TopSwitch)
                {
                    bool bFirst = true;
					EOpType CaseType = EOpType::NONE;
                    for (const ASTOpSwitch::FCase& c: TopSwitch->Cases)
                    {
                        if ( c.Branch )
                        {
                            if (bFirst)
                            {
								bFirst = false;
								CaseType = c.Branch->GetOpType();
                            }
                            else
                            {
                                if (CaseType !=c.Branch->GetOpType())
                                {
									CaseType = EOpType::NONE;
                                    break;
                                }
                            }
                        }
                    }
                }

                return bRecurse;
            });
        }
		*/

        return bModified;
    }

}

