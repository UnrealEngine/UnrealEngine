#!/usr/bin/verse
# Copyright Epic Games, Inc. All Rights Reserved.
# <versecmd-test>
# [expect]
# stdout_matches = ["^Hello, World!$"]
# </versecmd-test>

Name:string = "World"
Print("Hello, {Name}!")