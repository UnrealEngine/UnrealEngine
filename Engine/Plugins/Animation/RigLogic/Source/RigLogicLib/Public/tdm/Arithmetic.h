// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "tdm/Types.h"

namespace tdm {

namespace impl {

// A binary form's result, named so it is built in place and the compound member applied to it: the member's reference
// return, returned from a one-line form, would copy the temporary out.
template<typename V, typename A, typename R>
TDM_FORCE_INLINE V sum(const A& lhs, const R& rhs) {
    V result{lhs};
    result += rhs;
    return result;
}

template<typename V, typename A, typename R>
TDM_FORCE_INLINE V difference(const A& lhs, const R& rhs) {
    V result{lhs};
    result -= rhs;
    return result;
}

template<typename V, typename A, typename R>
TDM_FORCE_INLINE V product(const A& lhs, const R& rhs) {
    V result{lhs};
    result *= rhs;
    return result;
}

template<typename V, typename A, typename R>
TDM_FORCE_INLINE V quotient(const A& lhs, const R& rhs) {
    V result{lhs};
    result /= rhs;
    return result;
}

}  // namespace impl

}  // namespace tdm
