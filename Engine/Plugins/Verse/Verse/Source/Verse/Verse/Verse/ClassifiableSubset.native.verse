# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }

##################################################
# - Note that element type does NOT need to be comparable, although in practice it needs to be castable since all extension methods operate on castable subtypes. 
##################################################
@doc("A `classifiable_subset` is a container that holds a set of elements. {
      }A classifiable_subset can hold multiple elements of the same type.")
@experimental
@cpp_name("verse::classifiable_subset")
classifiable_subset<native><public>(element_type:type) := class<final><computes><internal>(diagnosable):
    @doc("Temporary function for constraining variance correctly.")
    CovarianceConstraint<protected>():?element_type = false
    
    Elements<native><internal>:[classifiable_subset_key(element_type)]element_type := map{}
    
    GetDiagnostic<override><native>()<reads>:diagnostic

##################################################
# Should be public and operate on `classifiable_subset` once the `ref` keyword exists, https://jira.it.epicgames.com/browse/SOL-7982.
##################################################

# TODO: make public once the `ref` keyword exists, https://jira.it.epicgames.com/browse/SOL-7982.
@doc("A `classifiable_subset_key` is used to remove dynamically added elements from a `classifiable_subset`. {
      }The returned key will also work in resulting sets from usage of the `+` operator as well as `FilterByType`.")
@experimental
@cpp_name("verse::classifiable_subset_key")
classifiable_subset_key<native><epic_internal>(element_type:type) := class<final><unique><transacts><internal>(diagnosable):
    @doc("Temporary function for constraining variance correctly.")
    CovarianceConstraint<protected>():?element_type = false
    
    GetDiagnostic<override><native>()<reads>:diagnostic

##################################################
# Internal helper method
##################################################

# TEMP: util code for casting to "castable_subtype(t) where t:type" since that does not compile in verse today, https://jira.it.epicgames.com/browse/SOL-7993
@experimental
@available{MinUploadedAtFNVersion := 3800}
(InInstance:t where t:castable_subtype(any)).IsOfType<native><internal>(query_type:castable_subtype(any))<reads><decides>:void

##################################################
# Public methods
##################################################

@doc("Constructs a `classifiable_subset` containing the `InElements`.")
@experimental
MakeClassifiableSubset<native><public>(InElements:[]t where t:type)<converges>:classifiable_subset(t)

@doc("Succeeds if `element_type` is not present in `InSet`.")
@experimental
@available{MinUploadedAtFNVersion := 3800}
(InSet:classifiable_subset(t) where t:castable_subtype(k), k:type).NotContains<internal>(element_type:castable_subtype(k))<decides><reads>:void=
    for:
        Key -> Element : InSet.Elements
    do: 
        not Element.IsOfType[element_type]

@doc("Succeeds if `element_type` is present in `InSet`.")
@experimental
@available{MinUploadedAtFNVersion := 3800}
(InSet:classifiable_subset(t) where t:castable_subtype(k), k:type).Contains<public>(element_type:castable_subtype(k))<decides><reads>:void=
    not InSet.NotContains[element_type]

@doc("Succeeds if all the `element_types` are present in `InSet`.")
@experimental
@available{MinUploadedAtFNVersion := 3800}
(InSet:classifiable_subset(t) where t:castable_subtype(k), k:type).ContainsAll<public>(element_types:[]castable_subtype(k))<decides><reads>:void=
    for (element_type : element_types):
        InSet.Contains[element_type]

@doc("Succeeds if none of the `element_types` are present in `InSet`.")
@experimental
@available{MinUploadedAtFNVersion := 3800}
(InSet:classifiable_subset(t) where t:castable_subtype(k), k:type).ContainsNone<internal>(element_types:[]castable_subtype(k))<decides><reads>:void=
    for:
        element_type : element_types
        Key -> Element : InSet.Elements
    do:
        not Element.IsOfType[element_type]

@doc("Succeeds if any of the `element_types` are present in `InSet`.")
@experimental
@available{MinUploadedAtFNVersion := 3800}
(InSet:classifiable_subset(t) where t:castable_subtype(k), k:type).ContainsAny<public>(element_types:[]castable_subtype(k))<decides><reads>:void=
    not InSet.ContainsNone[element_types]

@doc("Returns a new set that is the union of all elements in `InSetL` set and `InSetR`.")
@experimental
operator'+'<native><public>(InSetL:classifiable_subset(t), InSetR:classifiable_subset(t) where t:type)<transacts>:classifiable_subset(t)

@doc("Returns a new set that contains all the elements in `InSet` that are of type `element_type`.")
@experimental
@available{MinUploadedAtFNVersion := 3800}
(InSet:classifiable_subset(t) where t:castable_subtype(k), k:type).FilterByType<native><public>(element_type:castable_subtype(k))<transacts>:classifiable_subset(t)

##################################################
# TEMPORARY classifiable_subset_var
##################################################

# TODO: remove once the `ref` keyword exists, https://jira.it.epicgames.com/browse/SOL-7982.
@doc("TEMPORARY. Acts as a wrapper class for a classifiable_subset until `ref` keyword exists. {
      }This wrapper class will be removed once https://jira.it.epicgames.com/browse/SOL-7982 is complete.")
@experimental
@cpp_name("verse::classifiable_subset_var")
classifiable_subset_var<native><epic_internal>(element_type:type) := class<final><reads><internal>(diagnosable):
    @doc("Returns the underlying `classifiable_subset`.")
    Read<native><public>()<reads>:classifiable_subset(element_type)
    
    @doc("Writes `InSet` to the underlying `classifiable_subset`.")
    Write<native><public>(InSet:classifiable_subset(element_type))<writes>:void

    GetDiagnostic<override>()<reads>:diagnostic=
        Read().GetDiagnostic()

# TODO: remove once the `ref` keyword exists, https://jira.it.epicgames.com/browse/SOL-7982.
@doc("TEMPORARY. Constructs a `classifiable_subset_var` containing the `InElements`.")
@experimental
MakeClassifiableSubsetVar<native><epic_internal>(InElements:[]t where t:type)<reads><converges>:classifiable_subset_var(t)

# TODO: make this public and so that it operates on `classifiable_subset` once the `ref` keyword exists, https://jira.it.epicgames.com/browse/SOL-7982.
@doc("TEMPORARY. Adds `InElement` to `InSet` and returns a `classifiable_subset_key` for removing that very element from `InSet` again. {
      }This function will operate directly on classifiable_subset once https://jira.it.epicgames.com/browse/SOL-7982 is complete.")
@experimental
(InSet:classifiable_subset_var(t) where t:type).Add<native><epic_internal>(InElement:t)<transacts>:classifiable_subset_key(t)

# TODO: make this public and so that it operates on `classifiable_subset` once the `ref` keyword exists, https://jira.it.epicgames.com/browse/SOL-7982.
@doc("TEMPORARY. Removes the element corresponding to `InKey` from `InSet`, fails if the element was not present in `InSet` before trying to remove it. {
      }This function will operate directly on classifiable_subset once https://jira.it.epicgames.com/browse/SOL-7982 is complete.")
@experimental
(InSet:classifiable_subset_var(t) where t:type).Remove<native><epic_internal>(InKey:classifiable_subset_key(t))<transacts><decides>:void

# TODO: remove once the `ref` keyword exists, https://jira.it.epicgames.com/browse/SOL-7982.
@doc("TEMPORARY. Succeeds if `element_type` is present in `InSet`.")
@experimental
@available{MinUploadedAtFNVersion := 3800}
(InSet:classifiable_subset_var(t) where t:castable_subtype(k), k:type).Contains<epic_internal>(element_type:castable_subtype(k))<decides><reads>:void=
    InSet.Read().Contains[element_type]

# TODO: remove once the `ref` keyword exists, https://jira.it.epicgames.com/browse/SOL-7982.
@doc("TEMPORARY. Succeeds if all the `element_types` are present in `InSet`.")
@experimental
@available{MinUploadedAtFNVersion := 3800}
(InSet:classifiable_subset_var(t) where t:castable_subtype(k), k:type).ContainsAll<epic_internal>(element_types:[]castable_subtype(k))<decides><reads>:void=
    InSet.Read().ContainsAll[element_types]

# TODO: remove once the `ref` keyword exists, https://jira.it.epicgames.com/browse/SOL-7982.
@doc("TEMPORARY. Succeeds if any of the `element_types` are present in `InSet`.")
@experimental
@available{MinUploadedAtFNVersion := 3800}
(InSet:classifiable_subset_var(t) where t:castable_subtype(k), k:type).ContainsAny<epic_internal>(element_types:[]castable_subtype(k))<decides><reads>:void=
    InSet.Read().ContainsAny[element_types]

# TODO: remove once the `ref` keyword exists, https://jira.it.epicgames.com/browse/SOL-7982.
@doc("TEMPORARY. Returns a new set that is the union of all elements in `InSetL` set and `InSetR`.")
@experimental
operator'+'<epic_internal>(InSetL:classifiable_subset_var(t), InSetR:classifiable_subset_var(t) where t:type)<transacts>:classifiable_subset(t)=
    InSetL.Read() + InSetR.Read()

# TODO: remove once the `ref` keyword exists, https://jira.it.epicgames.com/browse/SOL-7982.
@doc("TEMPORARY. Returns a new set that contains all the elements in `InSet` that are of type `element_type`.")
@experimental
@available{MinUploadedAtFNVersion := 3800}
(InSet:classifiable_subset_var(t) where t:castable_subtype(k), k:type).FilterByType<epic_internal>(element_type:castable_subtype(k))<transacts>:classifiable_subset(t)=
    InSet.Read().FilterByType(element_type)
