# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# Dependency cycles between native classes:
# - Constructing a UClass for device or weapon requires the UClass for the other (but not the CDO).
# - Constructing the CDO for weapon requires the CDO for device (but not vice versa).

device<native> := class:
    Weapons<native>:[]weapon = array{}

weapon<native> := class:
    Device<native>:device = device{}

# TODO(SOL-9129): CDO construction is no longer scheduled using leniency,
# so the comments only describe what would happen if the tests were converted
# away from using default initializers.

# Out-of-order CDO construction and effects:
# - While constructing the rankings CDO, the rank NewObjects suspend on the rank CDO.
#   - The X CreateFields suspend on the rank objects, consuming the CreateFieldToken.
#   - The CreateField failure contexts consume the effect token.
#   - The rank constructor CallWithSelfs suspend on the rank objects.
# - Constructing the rank CDO unblocks these instructions from the rankings CDO constructor.
#   - If the rank constructors run before the X CreateFields, the CreateFieldToken ensures we still
#     use the initializers from the archetype expressions.
#   - The effect token ensures we did not start multiple sibling transactions simultaneously, so
#     that "earlier" failing CreateFields don't roll back "later" successful ones.

rankings<native> := class:
    One<native>:rank = rank{X := 50}
    Two<native>:rank = rank{X := 100}

rank<native> := class:
    Range<native>:range = range{}
    X<native>:int = 0

range<native> := class:
    X<native>:int = 0
    Y<native>:int = 0

# <converges> functions and effects:
# - While constructing the collision_element CDO, RequireConcreteDefaultField suspends on Stationary.
# - Constructing the capsule CDO suspends on the collision_element CDO, and consumes the effect token.
# - To unblock the collision_element CDO, we must be able to invoke MakeProfile without the effect token.

# This must be wrapped in a module to avoid interfering with the effect token for other tests in this file.
ConvergesAndEffects := module:
    collision_profile<native> := class:

    collision_element<native> := class:
        Profile<native>:collision_profile = CollisionProfiles.Stationary

    capsule<native> := class(collision_element):

    MakeProfile<native>()<converges>:collision_profile

    # This must be in a separate module for BPVM to schedule the initializer after binding the class.
    CollisionProfiles := module:
        Stationary<public>:collision_profile = MakeProfile()

# CDO subobjects contained in native structs:
# With a CDO containing a native struct containing an object, the struct constructor must ensure its
# own fields are concrete before allowing the outer CDO constructor to see the struct.

game_controller<native> := class:
    JoinInProgress:jip = jip{}

jip<native> := struct:
    TimeBeforeDisabled<native>:time_converter = time_converter{}

time_converter<native> := class:

# <converges> functions that run outside of their source transaction:

TestNativeConvergesFunction<native><public>()<converges>:int
# This should come before test_ordering_2
test_ordering_1<native> := class:
    T:?test_ordering_2 = option. test_ordering_2{X:=42}
    MyInt:int = TestNativeConvergesFunction()
test_ordering_2<native> := class<concrete><transacts>:
    X:int = 666

# CDO construction and interfaces:
# Fields inherited from interfaces must also be concrete before instantiation.

gm_balance<native> := class:
    Rewards:gm_balance_rewards = gm_balance_rewards{}

gm_balance_rewards<native> := class(class_interface):

class_interface := interface:
    var Refs:vcontainer = vcontainer{}

vcontainer := class:

# Leniency in for loops:

battle_property_float := class:

player_battle_interface := class:
    DamageScale:[]battle_property_float = for (I := Begin..End):
        battle_property_float{}

Begin:int = 0
End:int = 2
