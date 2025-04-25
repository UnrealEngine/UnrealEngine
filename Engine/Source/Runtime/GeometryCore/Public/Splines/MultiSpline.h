// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "SplineInterfaces.h"
#include "BoxTypes.h"
#include "SplineTypeRegistry.h"
#include "Spline.h"

namespace UE
{
namespace Geometry
{
namespace Spline
{

/**
 * Multi-spline implementation that can contain other splines
 * Provides attribute functionality while allowing direct access to implementation-specific methods
 */
template <typename SPLINETYPE>
class TMultiSpline : public TSplineWrapper<SPLINETYPE>
{
public:
    enum class EMappingRangeSpace: uint8
    {
        Normalized,
        Parent
    };

private:
    /* Internal structure for child splines */
    struct FChildSpline
    {
        float MapParameterToChildSpace(float ParentParameter, const FInterval1f& ParentSpace) const
        {
            if (!Spline)
            {
                return 0.f;
            }
    
            FInterval1f ChildSpace = Spline->GetParameterSpace();
            FInterval1f MappedParentRange = GetParentSpaceRange(ParentSpace);
    
            float T = MappedParentRange.GetT(ParentParameter);
            return ChildSpace.Interpolate(T);
        }
    
        float MapParameterFromChildSpace(float ChildParameter, const FInterval1f& ParentSpace) const
        {
            if (!Spline)
            {
                return 0.f;
            }
    
            FInterval1f ChildSpace = Spline->GetParameterSpace();
            FInterval1f MappedParentRange = GetParentSpaceRange(ParentSpace);
    
            float T = ChildSpace.GetT(ChildParameter);
            return MappedParentRange.Interpolate(T);
        }

        FInterval1f GetParentSpaceRange(const FInterval1f& ParentSpace) const
        {
            switch(MappingRangeSpace)
            {
                case EMappingRangeSpace::Normalized:
                    return FInterval1f(ParentSpace.Interpolate(MappingRange.Min), ParentSpace.Interpolate(MappingRange.Max));

                case EMappingRangeSpace::Parent:
                    return MappingRange;
                    
                default:
                    return FInterval1f::Empty();
            }
        }

        EMappingRangeSpace GetMappingRangeSpace() const
        { 
            return MappingRangeSpace;
        }

        void SetMappingRangeSpace(EMappingRangeSpace InMappingRangeSpace, const FInterval1f& ParentSpace)
        {
            if (MappingRangeSpace == InMappingRangeSpace)
            {
                return;
            }

            switch(InMappingRangeSpace)
            {
                case EMappingRangeSpace::Normalized:
                    MappingRange = FInterval1f(ParentSpace.GetT(MappingRange.Min), ParentSpace.GetT(MappingRange.Max));
                    break;

                case EMappingRangeSpace::Parent:
                    MappingRange = FInterval1f(ParentSpace.Interpolate(MappingRange.Min), ParentSpace.Interpolate(MappingRange.Max));
                    break;

                default:
                    break;
            }

            MappingRangeSpace = InMappingRangeSpace;
        }

        EMappingRangeSpace MappingRangeSpace = EMappingRangeSpace::Normalized;
        FInterval1f MappingRange = FInterval1f(0.f, 1.f);
        TUniquePtr<ISplineInterface> Spline;
    };

public:
    using SplineType = typename TSplineWrapper<SPLINETYPE>::SplineType;
	
    SplineType& GetSpline() { return TSplineWrapper<SPLINETYPE>::InternalSpline; }
    const SplineType& GetSpline() const { return TSplineWrapper<SPLINETYPE>::InternalSpline; }
    
    /**
     * Gets an attribute channel of the specified type and tries to cast it to the expected implementation type
     * @param Name Name of the attribute channel
     * @return Pointer to the channel implementation, or nullptr if not found or can't be cast
     */
    template <typename ImplType>
    ImplType* GetAttributeChannelImpl(FName Name) const
    {
        if (const FChildSpline* ExistingChannel = Children.Find(Name))
        {
            if (ExistingChannel->Spline.IsValid())
            {
                // Try to cast to the implementation type (this is safe as it's just a pointer cast)
                // The caller is responsible for ensuring the correct ImplType
                return static_cast<ImplType*>(ExistingChannel->Spline.Get());
            }
        }
        return nullptr;
    }

    /**
     * Gets an attribute channel interface of the specified type
     * @param Name Name of the attribute channel
     * @return Pointer to the channel interface, or nullptr if not found
     */
    template <typename AttrType>
    TSplineInterface<AttrType>* GetAttributeChannel(FName Name) const
    {
        if (const FChildSpline* ExistingChannel = Children.Find(Name))
        {
            if (ExistingChannel->Spline.IsValid())
		    {
			    const FName TypeName = TSplineValueTypeTraits<AttrType>::Name;
                const FName ExistingTypeName = ExistingChannel->Spline->GetValueTypeName();
			    
			    if (TypeName == ExistingTypeName)
			    {
                        return static_cast<TSplineInterface<AttrType>*>(ExistingChannel->Spline.Get());
			    }

			    // Channel exists but with a different type
			    UE_LOG(LogSpline, Warning, TEXT("Failed to fetch attribute channel '%s': Channel already exists with type '%s', but requested type is '%s'."),
					    *Name.ToString(), *ExistingTypeName.ToString(), *TypeName.ToString());
		    }
        }

		return nullptr;
    }

    /**
     * Maps a parameter from parent space to child space
     * @param Name Name of the child spline
     * @param Parameter Parameter in parent space
     * @return Parameter mapped to child space
     */
    float MapParameterToChildSpace(FName Name, float Parameter) const
    {
        if (const FChildSpline* Child = Children.Find(Name))
        {
            return Child->MapParameterToChildSpace(Parameter, GetSpline().GetParameterSpace());
        }

        return 0.f;
    }
    
    /**
     * Maps a parameter from child space to parent space
     * @param Name Name of the child spline
     * @param Parameter Parameter in child space
     * @return Parameter mapped to parent space
     */
    float MapParameterFromChildSpace(FName Name, float Parameter) const
    {
        if (const FChildSpline* Child = Children.Find(Name))
        {
            return Child->MapParameterFromChildSpace(Parameter, GetSpline().GetParameterSpace());
        }
        
        return 0.f;
    }

    /**
     * Creates an attribute channel with the specified type and implementation name
     * @param Name Name of the channel to create
     * @param ImplName Name of the implementation to use, defaults to "BSpline3"
     * @return True if channel was created successfully
     */
    template <typename AttrType>
    bool CreateAttributeChannel(const FName& Name, const FName& ImplName)
    {
        // Check if channel already exists
        if (Children.Contains(Name))
        {
            UE_LOG(LogSpline, Warning, TEXT("Failed to create attribute channel '%s': Channel already exists."), *Name.ToString());
            return false;
        }

        // Look up the type ID
        uint32 TypeId = FSplineTypeRegistry::GetTypeId(ImplName, TSplineValueTypeTraits<AttrType>::Name);
        if (TypeId == 0)
        {
            UE_LOG(LogSpline, Error, TEXT("Failed to find type ID for implementation '%s' with value type '%s'."),
                   *ImplName.ToString(), *TSplineValueTypeTraits<AttrType>::Name.ToString());
            return false;
        }

        // Create child spline by type ID
        TUniquePtr<ISplineInterface> NewSpline = FSplineTypeRegistry::CreateSpline(TypeId);
        if (!NewSpline)
        {
                UE_LOG(LogSpline, Error, TEXT("Failed to create spline of type '%s'/'%s' (ID: 0x%08X) for attribute channel '%s'."),
               *ImplName.ToString(), *TSplineValueTypeTraits<AttrType>::Name.ToString(), TypeId, *Name.ToString());
            return false;
        }

        // Verify that the created spline is of the expected value type
        if (NewSpline->GetValueTypeName() != TSplineValueTypeTraits<AttrType>::Name)
        {
            UE_LOG(LogSpline, Error, TEXT("Created spline has incorrect value type. Expected '%s', got '%s'."),
                   *TSplineValueTypeTraits<AttrType>::Name.ToString(), *NewSpline->GetValueTypeName().ToString());
            return false;
        }

        // Add to children map
        FChildSpline& Child = Children.Add(Name);
        Child.Spline = MoveTemp(NewSpline);
        Child.MappingRangeSpace = EMappingRangeSpace::Normalized;
        Child.MappingRange = FInterval1f(0.0f, 1.0f);

        return true;
    }

    /**
     * Clears all values from a specific attribute channel
     * @param Name - Name of the attribute channel to clear
     * @return true if the channel was found and cleared, false otherwise
     */
    bool ClearAttributeChannel(const FName& Name)
    {
        if (const FChildSpline* Channel = Children.Find(Name))
        {
            Channel->Spline->Clear();
            return true;
        }
        return false;
    }

    /**
     * Checks for an attribute channel called Name
     * @param Name - Name of the attribute channel to find
     * @return true if an attribute channel called Name exists.
     */
    bool HasAttributeChannel(const FName& Name) const
    {
        if (const FChildSpline* Channel = Children.Find(Name))
        {
            return true;
        }
        return false;
    }
    
    /**
     * Gets a value from an attribute channel at the specified parameter
     * @param Name Name of the attribute channel
     * @param Parameter Parameter in parent space
     * @return Attribute value at the parameter
     */
    template <typename AttrType>
    AttrType EvaluateAttribute(const FName& Name, float Parameter) const
    {
        TSplineInterface<AttrType>* Channel = GetAttributeChannel<AttrType>(Name);
        if (!Channel)
        {
            return AttrType();
        }

        // Map parameter to child space
        float ChildParameter = MapParameterToChildSpace(Name, Parameter);
        
        // Evaluate in child space
        return Channel->Evaluate(ChildParameter);
    }

    /**
     * Sets the mapping range for an attribute channel
     * @param Name Name of the attribute channel
     * @param Range New mapping range
     * @param RangeSpace Space of the range (normalized or parent)
     * @return True if successful
     */
    bool SetAttributeChannelRange(FName Name, const FInterval1f& Range, EMappingRangeSpace RangeSpace)
    {
        FChildSpline* Child = Children.Find(Name);
        if (!Child)
        {
            return false;
        }
   
        Child->MappingRange = Range;
        Child->MappingRangeSpace = RangeSpace;
        return true;
    }
    
private:
    TMap<FName, FChildSpline> Children;
};

} // end namespace UE::Geometry::Spline
} // end namespace UE::Geometry
} // end namespace UE