#!/usr/bin/verse
# Copyright Epic Games, Inc. All Rights Reserved.
# <versecmd-test>
# [expect]
# stdout_matches = ["^Hello, World!$"]
# </versecmd-test>

Main(Args:[]string, Env:[string]string)<suspends>:void=
    Name := "World"
    Print("Hello, {Name}!")