# Copyright Epic Games, Inc. All Rights Reserved.

using { /Verse.org/Native }

@doc("Stably sort `Array` using `Less` where `Less` succeeding indicates `Left` should precede `Right`")
SortBy<native><public>(Array:[]t, Less(Left:t, Right:t)<computes><decides>:void where t:type)<computes>:[]t
