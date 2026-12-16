"""Basic Numba tests for all supported types.

Smallest possible tests with a mixture of Python and Numba: Python
providers to produce data, Numba algorithms to transform them, and Python
observers for verification.
"""

from numbers import Integral, Number

import numba
import numpy as np
from numba import njit

from phlex import Variant, concurrency

N_ITERS = 5000

@njit
def busy_work_as(T: type, n_iters: Integral, seed: Integral) -> Number:
    """Burn a controllable amount of CPU time for testing purposes.

    Args:
        T (type): result type
        n_iters (Integral): linear scaler of work.
        seed (Integral): factor to prevent over-optimization.

    Returns:
        Number: fake result that can't be optimized away.
    """
    # xorshift64 state; must be non-zero or it gets stuck at 0
    x = np.uint64(seed) | np.uint64(1)

    # Typed shift constants: mixing uint64 with Python ints would
    # make Numba promote to float64
    s13 = np.uint64(13)
    s7 = np.uint64(7)
    s17 = np.uint64(17)

    for _ in range(n_iters):
        x ^= x << s13
        x ^= x >> s7
        x ^= x << s17

    return T(x)  # forced wrap-around conversion if necessary

def worker(i: Number, j: Number) -> Number:
    """Worker doing some work.

    This worker algorithm does some work. When it is done, it returns the
    result of what it did.

    Args:
        i (Number): First input.
        j (Number): Second input.

    Returns:
        Number: The output
    """
    return busy_work_as(type(i), N_ITERS, int(i+j)) # type: ignore


# arg0 suff, arg1 suff, type, result
specs = (
    ("i", "j", np.int32, 1),
    ("u1", "u2", np.uint32, 1),
    ("l1", "l2", np.int64, 1),
    ("ul1", "ul2", np.uint64, 100),
    ("f1", "f2", np.float32, 1.0),
    ("d1", "d2", np.float64, 1.0),
)


def PHLEX_REGISTER_ALGORITHMS(m, config):
    """Register Numba-jited `worker` algorithm variants as a transformation.

    Use the standard Phlex `transform` registration to insert a node in the
    execution graph of a Numba-jited Python function that receives two inputs
    and produces an output.

    Similarly, use the standard Phlex `observe` to add verifier nodes.

    Args:
        m (internal): Phlex registrar representation.
        config (internal): Phlex configuration representation.

    Returns:
        None
    """

    def new_o(T, x):
        def o(y):
            assert y == busy_work_as(T, N_ITERS, int(x))

        return o

    for arg0, arg1, t, res in specs:
        tn = t.__name__

        # GIL-free transforms, which run 100% in C/C++
        f_a = numba.cfunc(f"{tn}({tn}, {tn})", nogil=True, nopython=True, cache=True)(worker)
        m.transform(
            f_a,
            name="worker_" + tn,
            input_family=[
                {"creator": "input", "layer": "event", "suffix": arg0},
                {"creator": "input", "layer": "event", "suffix": arg1},
            ],
            output_product_suffixes=["sum_" + tn],
            concurrency=concurrency.unlimited,
        )

        # GIL-free observers
        f_o = numba.cfunc(f"void({tn})", nogil=True, nopython=True, cache=True)(new_o(t, res))
        m.observe(
            #Variant(new_o(res, t), {"y": t, "return": None}, name="obs_"+tn),
            f_o,
            name="obs_" + tn,
            input_family=[{"creator": "worker_" + tn, "layer": "event", "suffix": "sum_" + tn}],
            concurrency=concurrency.unlimited,
        )

    # GIL-releasing transform, called through the wrapper; this is a special case
    # to hit the thread state caching code and only tested on ints, since all types
    # follow the same path
    f_aw = numba.njit("int32(int32, int32)", nogil=True, cache=True)(worker)

    def wrapped_gilreleasing(i: int, j: int) -> int:
        return f_aw(i, j)

    m.transform(
        wrapped_gilreleasing,
        name="wrapped_worker_int32",
        input_family=[
            {"creator": "input", "layer": "event", "suffix": "i"},
            {"creator": "input", "layer": "event", "suffix": "j"},
        ],
        output_product_suffixes=["wrapped_sum_int32"],
        concurrency=concurrency.unlimited,
    )

    m.observe(
        Variant(new_o(np.int32, 1), {"y": int, "return": None}, name="obs_wrapped_int32"),
        input_family=[
            {"creator": "wrapped_worker_int32", "layer": "event", "suffix": "wrapped_sum_int32"}
        ],
        concurrency=concurrency.serial,
    )
