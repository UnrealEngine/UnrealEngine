# Copyright Epic Games, Inc. All Rights Reserved.

# Concurrency.

Tick<public>()<suspends>:int = 1

RunBoth<public>()<suspends>:int =
    Results := sync:
        Tick()
        Tick()
    Results(0) + Results(1)

FirstOf<public>()<suspends>:int =
    race:
        Tick()
        Tick()

signals<public> := class:
    Ready<public>:event() = event(){}

WaitReady<public>(S:signals)<suspends>:void =
    S.Ready.Await()

Launch<public>(S:signals):void =
    spawn{WaitReady(S)}
