# Copyright Epic Games, Inc. All Rights Reserved.

class_with_do_clause<native> := class:
    block{CoroUtils.LogEvent("class_with_do_clause")}

MakeClassWithDoClause<native>()<transacts>:class_with_do_clause

TestMakeClassWithDoClause<native_callable>()<transacts><decides>:void=
    CoroUtils.Reset()
    MakeClassWithDoClause()
    CoroUtils.GetEventLogString() = "class_with_do_clause"
