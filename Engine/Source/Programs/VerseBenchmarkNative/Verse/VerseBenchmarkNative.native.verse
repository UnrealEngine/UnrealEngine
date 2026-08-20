# Copyright Epic Games, Inc. All Rights Reserved.

using { /Verse.org/Native }

# Runs the native C++ implementation of the n-body benchmark using the supplied flattened body data.
RunNBodyBenchmark<public><native>(
    InitialBodies:[]float,
    BodyCount:int,
    BodyFieldCount:int,
    MaxN:int,
    MaxMultiple:int
)<transacts><decides>:float

# Calculates one n-body interaction in C++, then calls back into Verse to transactionally update both bodies.
AdvanceNBodyPair<public><native>(
    UpdateI(VX:float, VY:float, VZ:float)<transacts>:void,
    UpdateJ(VX:float, VY:float, VZ:float)<transacts>:void,
    IX:float, IY:float, IZ:float, IVX:float, IVY:float, IVZ:float, IMass:float,
    JX:float, JY:float, JZ:float, JVX:float, JVY:float, JVZ:float, JMass:float,
    DT:float
)<transacts>:void
