// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/PlatformMath.h"
#include "HAL/UnrealMemory.h"
#include "Misc/AssertionMacros.h"
#include "MuR/Model.h"
#include "MuR/ModelPrivate.h"
#include "MuR/Operations.h"
#include "MuR/ParametersPrivate.h"
#include "MuR/Ptr.h"
#include "MuR/System.h"
#include "MuR/SystemPrivate.h"

namespace mu
{

    //---------------------------------------------------------------------------------------------
    //! Decide what operations are an "add resource" since they are handled differently sometimes.
    //---------------------------------------------------------------------------------------------
    inline bool VisitorIsAddResource(const EOpType& type)
    {
        return  type == EOpType::IN_ADDIMAGE ||
                type == EOpType::IN_ADDMESH;
    }


    //---------------------------------------------------------------------------------------------
    //! Code visitor that:
    //! - is top-down
    //! - cannot change the visited instructions.
    //! - will not visit twice the same instruction with the same state.
    //! - Its iterative
    //---------------------------------------------------------------------------------------------
    template<typename STATE=int32>
    class UniqueConstCodeVisitorIterative
    {
    public:

        UniqueConstCodeVisitorIterative( bool skipResources=false )
        {
            // Default state
            States.Add(STATE());
            CurrentState = 0;
            bSkipResources = skipResources;
        }

        //! Ensure virtual destruction
        virtual ~UniqueConstCodeVisitorIterative() {}

    protected:

        //!
        void SetDefaultState(const STATE& s)
        {
            States[0] = s;
        }

        //!
        const STATE& GetDefaultState() const
        {
            return States[0];
        }

        //! Use this from visit to access the state at the time of processing the current
        //! instruction.
        STATE GetCurrentState() const
        {
            return States[CurrentState];
        }

        //! For manual recursion that changes the state for a specific path.
        void RecurseWithState(OP::ADDRESS at, const STATE& newState)
        {
			int32 it = States.Find(newState);
            if (it==INDEX_NONE)
            {
                States.Add(newState);
            }
            int32 StateIndex = States.IndexOfByKey(newState);

            Pending.Add( FPending(at,StateIndex) );
        }

        //! For manual recursion that doesn't change the state for a specific path.
        void RecurseWithCurrentState(OP::ADDRESS at)
        {
            Pending.Add( FPending(at,CurrentState) );
        }

        //! Can be called from visit to set the state to visit all children ops
        void SetCurrentState(const STATE& newState)
        {
            int32 it = States.Find(newState);
            if (it==INDEX_NONE)
            {
                States.Add(newState);
            }
            CurrentState = States.Find(newState);
        }


        void Traverse( OP::ADDRESS root, FProgram& program )
        {
            Pending.Reserve( program.OpAddress.Num() );

            // Visit the given root
            Pending.Add( FPending(root,0) );
            Recurse( program );
         }

        void FullTraverse( FProgram& program )
        {
            // Visit all the state roots
            for ( int32 p=0; p<program.States.Num(); ++p )
            {
                Pending.Add(FPending(program.States[p].Root,0) );
                Recurse( program );
            }
        }


    private:

        //! Do the actual work by overriding this in the derived classes.
        //! Return true if the traverse has to continue with the children of "at"
        virtual bool Visit( OP::ADDRESS at, FProgram& program ) = 0;

        //! Operations to be processed
        struct FPending
        {
            FPending()
            {
                at = 0;
                StateIndex = 0;
            }
            FPending(OP::ADDRESS _at, int32 _stateIndex)
            {
                at = _at;
                StateIndex = _stateIndex;
            }

            OP::ADDRESS at;
            int32 StateIndex;
        };
		TArray<FPending> Pending;

        //! States found so far
		TArray<STATE> States;

        //! Index of the current state, from the States array.
        int32 CurrentState;

        //! If true, operations adding resources (meshes or images) will only
        //! have the base operation recursed, but not the resources.
        bool bSkipResources;

        //! Array of states visited for each operation.
        //! Empty array means operation not visited at all.
		TArray<TArray<int32>> m_visited;

        //! Process all the pending operations and visit all children if necessary
        void Recurse( FProgram& program )
        {
			m_visited.Empty();
			m_visited.SetNum(program.OpAddress.Num());

            while ( Pending.Num() )
            {
                OP::ADDRESS at = Pending.Last().at;
                CurrentState = Pending.Last().StateIndex;
                Pending.Pop();

                bool bRecurse = false;

                bool visitedInThisState = m_visited[at].Contains(CurrentState);
                if (!visitedInThisState)
                {
                    m_visited[at].Add(CurrentState);

                    // Visit may change current state
                    bRecurse = Visit( at, program );
                }

                if (bRecurse)
                {
                    ForEachReference( program, at, [&](OP::ADDRESS ref)
                    {
                        if (ref)
                        {
                            Pending.Add( FPending(ref,CurrentState) );
                        }
                    });
                }
            }
        }

    };


    //---------------------------------------------------------------------------------------------
    //! Code visitor that:
    //! - is top-down
    //! - cannot change the instructions.
    //! - will repeat visits to the instructions that have multiple references.
    //! - Its iterative
    //---------------------------------------------------------------------------------------------
    template<class STATE=int32>
    class RepeatConstCodeVisitorIterative
    {
    public:

        RepeatConstCodeVisitorIterative( bool skipResources=false )
        {
            // Default state
            States.Add(STATE());
            CurrentState = 0;
            bSkipResources = skipResources;
        }

        //! Ensure virtual destruction
        virtual ~RepeatConstCodeVisitorIterative() {}

    protected:

        //!
        void SetDefaultState(const STATE& s)
        {
            States[0] = s;
        }

        //!
        const STATE& GetDefaultState() const
        {
            return States[0];
        }

        //! Use this from visit to access the state at the time of processing the current
        //! instruction.
        const STATE& GetCurrentState() const
        {
            return States[CurrentState];
        }

        //! For manual recursion that changes the state for a specific path.
        void RecurseWithState(OP::ADDRESS At, const STATE& NewState)
        {
            int32 StateIndex = States.Find(NewState);
            if (StateIndex ==INDEX_NONE)
            {
				StateIndex = States.Add(NewState);
            }

            //check(at<1000000);
            Pending.Add( FPending(At,StateIndex) );
        }

        //! For manual recursion that doesn't change the state for a specific path.
        void RecurseWithCurrentState(OP::ADDRESS at)
        {
            //check(at<1000000);
            Pending.Add( FPending(at,CurrentState) );
        }

        //! Can be called from visit to set the state to visit all children ops
        void SetCurrentState(const STATE& NewState)
        {
			int32 StateIndex = States.Find(NewState);
			if (StateIndex == INDEX_NONE)
			{
				StateIndex = States.Add(NewState);
			}

			CurrentState = StateIndex;
        }


        void Traverse( OP::ADDRESS Root, FProgram& Program )
        {
            Pending.reserve(Program.OpAddress.Num() );

            // Visit the given root
            Pending.Add( FPending(Root,0) );
            Recurse(Program);
        }

        void FullTraverse( FProgram& Program)
        {
            // Visit all the state roots
            for ( int32 p=0; p<Program.States.Num(); ++p )
            {
                Pending.Add(FPending(Program.States[p].Root,0) );
                Recurse(Program);
            }
        }


    private:

        //! Do the actual work by overriding this in the derived classes.
        //! Return true if the traverse has to continue with the children of "at"
        virtual bool Visit( OP::ADDRESS, FProgram& ) = 0;

        //! Operations to be processed
        struct FPending
        {
            FPending()
            {
                at = 0;
                StateIndex = 0;
            }
            FPending(OP::ADDRESS InAt, int32 _stateIndex)
            {
                at = InAt;
                StateIndex = _stateIndex;
            }

            OP::ADDRESS at;
            int32 StateIndex;
        };
        TArray<FPending> Pending;

        //! States found so far
		TArray<STATE> States;

        //! Index of the current state, from the States array.
        int32 CurrentState;

        //! If true, operations adding resources (meshes or images) will only
        //! have the base operation recursed, but not the resources.
        bool bSkipResources;


        //! Process all the pending operations and visit all children if necessary
        void Recurse( FProgram& program )
        {
            while ( Pending.Num() )
            {
                OP::ADDRESS at = Pending.back().at;
                CurrentState = Pending.back().StateIndex;
                Pending.pop_back();

                bool bRecurse = false;

                // Visit may change current state
                bRecurse = Visit( at, program );

                if (bRecurse)
                {
                    if (bSkipResources && VisitorIsAddResource(program.GetOpType(at)))
                    {
						OP::InstanceAddArgs args = program.GetOpArgs<OP::InstanceAddArgs>(at);

                        // Recurse only the base
                        OP::ADDRESS base = args.instance;
                        if (base)
                        {
							check(base<program.OpAddress.Num());
                            Pending.Add( FPending(base,CurrentState) );
                        }
                    }
                    else
                    {
                        ForEachReference( program, at, [&](OP::ADDRESS ref)
                        {
                            if (ref)
                            {
								check(ref<program.OpAddress.Num());
                                Pending.Add( FPending(ref,CurrentState) );
                            }
                        });
                    }
                }
            }
        }

    };


    //---------------------------------------------------------------------------------------------
    //! Code visitor template for visitors that:
    //! - only traverses the operations that are relevant for a given set of parameter values. It
    //! only considers the discrete parameters like integers and booleans. In the case of forks
    //! caused by continuous parameters like float weights for interpolation, all the branches are
    //! traversed.
    //! - cannot change the instructinos
    //---------------------------------------------------------------------------------------------
    struct COVERED_CODE_VISITOR_STATE
    {
        uint16 m_underResourceCount = 0;

        bool operator==(const COVERED_CODE_VISITOR_STATE& o) const
        {
            return m_underResourceCount==o.m_underResourceCount;
        }
    };

    template<typename PARENT,typename STATE>
    class DiscreteCoveredCodeVisitorBase : public PARENT
    {
    public:

        DiscreteCoveredCodeVisitorBase
            (
                FSystem::Private* InSystem,
                const TSharedPtr<const FModel>& InModel,
                const TSharedPtr<const FParameters>& InParams,
                unsigned InLodMask,
                bool bSkipResources=false
            )
            : PARENT(bSkipResources)
        {
            System = InSystem;
            Model = InModel;
            Params = InParams.Get();
            LODMask = InLodMask;

            // Visiting state
            PARENT::SetDefaultState( STATE() );
        }

        void Run( OP::ADDRESS at  )
        {
            PARENT::SetDefaultState( STATE() );

            PARENT::Traverse( at, Model->GetPrivate()->Program );
        }

    protected:

        virtual bool Visit( OP::ADDRESS at, FProgram& program )
        {
            bool bRecurse = true;

            EOpType type = program.GetOpType(at);

            switch ( type )
            {
            case EOpType::NU_CONDITIONAL:
            case EOpType::SC_CONDITIONAL:
            case EOpType::CO_CONDITIONAL:
            case EOpType::IM_CONDITIONAL:
            case EOpType::ME_CONDITIONAL:
            case EOpType::LA_CONDITIONAL:
            case EOpType::IN_CONDITIONAL:
			case EOpType::ED_CONDITIONAL:
            {
				OP::ConditionalArgs args = program.GetOpArgs<OP::ConditionalArgs>(at);

                bRecurse = false;

                PARENT::RecurseWithCurrentState( args.condition );

                // If there is no expression, we'll assume true.
                bool value = true;

                if (args.condition)
                {
                    value = System->BuildBool(Model, Params, args.condition);
                }

                if (value)
                {
                    PARENT::RecurseWithCurrentState( args.yes );
                }
                else
                {
                    PARENT::RecurseWithCurrentState( args.no );
                }
                break;
            }

            case EOpType::NU_SWITCH:
            case EOpType::SC_SWITCH:
            case EOpType::CO_SWITCH:
            case EOpType::IM_SWITCH:
            case EOpType::ME_SWITCH:
            case EOpType::LA_SWITCH:
            case EOpType::IN_SWITCH:
			case EOpType::ED_SWITCH:
            {
                bRecurse = false;

				const uint8* data = program.GetOpArgsPointer(at);
				
				OP::ADDRESS VarAddress;
				FMemory::Memcpy( &VarAddress, data, sizeof(OP::ADDRESS));
				data += sizeof(OP::ADDRESS);

                if (VarAddress)
                {
					OP::ADDRESS DefAddress;
					FMemory::Memcpy( &DefAddress, data, sizeof(OP::ADDRESS));
					data += sizeof(OP::ADDRESS);

					uint32 CaseCount;
					FMemory::Memcpy( &CaseCount, data, sizeof(uint32));
					data += sizeof(uint32);

                    PARENT::RecurseWithCurrentState( VarAddress );

                    int32 var = System->BuildInt( Model, Params, VarAddress );

					OP::ADDRESS valueAt = DefAddress;
					for (uint32 C = 0; C < CaseCount; ++C)
					{
						int32 Condition;
						FMemory::Memcpy( &Condition, data, sizeof(int32));		
						data += sizeof(int32);

						OP::ADDRESS At;
						FMemory::Memcpy( &At, data, sizeof(OP::ADDRESS));
						data += sizeof(OP::ADDRESS);

						if (At && var == (int32)Condition)
						{
							valueAt = At;
							break;	
						}
					}

					PARENT::RecurseWithCurrentState( valueAt );
                }

                break;
            }


            case EOpType::IN_ADDLOD:
            {
                bRecurse = false;

				const uint8* Data = program.GetOpArgsPointer(at);

				uint8 LODCount;
				FMemory::Memcpy(&LODCount, Data, sizeof(uint8));
				Data += sizeof(uint8);

                STATE NewState = PARENT::GetCurrentState();
                for (int8 LODIndex=0; LODIndex < LODCount;++LODIndex)
                {
					OP::ADDRESS LODAddress;
					FMemory::Memcpy(&LODAddress, Data, sizeof(OP::ADDRESS));
					Data += sizeof(OP::ADDRESS);
					
					if (LODAddress)
                    {
                        bool bSelected = ( (1<< LODIndex) & LODMask ) != 0;
                        if (bSelected)
                        {
                            PARENT::RecurseWithState(LODAddress, NewState);
                        }
                    }
                }
                break;
            }


            case EOpType::IN_ADDMESH:
            {
				OP::InstanceAddArgs args = program.GetOpArgs<OP::InstanceAddArgs>(at);

                bRecurse = false;

                PARENT::RecurseWithCurrentState(args.instance);

                STATE newState = PARENT::GetCurrentState();
                newState.m_underResourceCount=1;

                OP::ADDRESS meshAt = args.value;
                if (meshAt)
                {
                    PARENT::RecurseWithState(meshAt, newState);
                }
                break;
            }


            case EOpType::IN_ADDIMAGE:
            {
				OP::InstanceAddArgs args = program.GetOpArgs<OP::InstanceAddArgs>(at);

                bRecurse = false;

                PARENT::RecurseWithCurrentState(args.instance);

                STATE newState = PARENT::GetCurrentState();
                newState.m_underResourceCount=1;

                OP::ADDRESS imageAt = args.value;
                if (imageAt)
                {
                    PARENT::RecurseWithState(imageAt, newState);
                }
                break;
            }

            default:
                break;
            }

            return bRecurse;
        }


    protected:
        FSystem::Private* System = nullptr;
		TSharedPtr<const FModel> Model;
        const FParameters* Params = nullptr;
        unsigned LODMask = 0;
    };


    //---------------------------------------------------------------------------------------------
    //! Code visitor that:
    //! - only traverses the operations that are relevant for a given set of parameter values. It
    //! only considers the discrete parameters like integers and booleans. In the case of forks
    //! caused by continuous parameters like float weights for interpolation, all the branches are
    //! traversed.
    //! - cannot change the instructions
    //! - will not repeat visits to instructions with the same state
    //! - the state has to be a compatible with COVERED_CODE_VISITOR_STATE
    //---------------------------------------------------------------------------------------------
    template<typename COVERED_STATE=COVERED_CODE_VISITOR_STATE>
    class UniqueDiscreteCoveredCodeVisitor :
            public DiscreteCoveredCodeVisitorBase
            <
            UniqueConstCodeVisitorIterative<COVERED_STATE>,
            COVERED_STATE
            >
    {
        using PARENT=DiscreteCoveredCodeVisitorBase<UniqueConstCodeVisitorIterative<COVERED_STATE>, COVERED_STATE>;

    public:

        UniqueDiscreteCoveredCodeVisitor
            (
                FSystem::Private* InSystem,
				const TSharedPtr<const FModel>& InModel,
                const TSharedPtr<const FParameters>& InParams,
                uint32 InLodMask
            )
            : PARENT(InSystem, InModel, InParams, InLodMask )
        {
        }

    };



    //---------------------------------------------------------------------------------------------
    //! Calculate all the parameters found under a particular operation
    //! It has an internal cache, so don't reuse objects of this class if the program changes.
    //---------------------------------------------------------------------------------------------
    class MUTABLERUNTIME_API SubtreeParametersVisitor
    {
    public:

        void Run( OP::ADDRESS Root, const FProgram& );

        //! After Run, list of relevant parameters.
		TArray<int32> RelevantParams;

    private:

		TArray<int32> CurrentParams;
		TArray<uint8> Visited;
		TArray<OP::ADDRESS> Pending;

        // Result cache
        TMap< OP::ADDRESS, TArray<int32> > ResultCache;
    };


}

