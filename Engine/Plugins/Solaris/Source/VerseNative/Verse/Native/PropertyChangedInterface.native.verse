# Copyright Epic Games, Inc. All Rights Reserved.

using{ /Verse.org/Native }

@cpp_name("verse::property_changed_interface")
property_changed_interface<native><epic_internal> := interface:

    OnPropertyChangedFromVerse<epic_internal>(PropertyName:string)<transacts>:void