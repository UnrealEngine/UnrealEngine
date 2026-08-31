# Copyright Epic Games, Inc. All Rights Reserved.

# This arrangement of classes used to crash the VerseVM code generator
# 1. while binding class_u with class_v not yet defined
# 2. while binding class_u with enum_x not yet defined
# so we're sanity checking it here

class_u<native> := class():
   V<native> : ?class_v = false
   U<native> : ?class_u = false # check that we can bind ourselves
   X<native> : enum_x = enum_x.Two

class_v<native> := class<abstract><final_super>(class_w):

class_w<native> := class():

enum_x<native> := enum:
    One
    Two
    Three