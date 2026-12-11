"""Explicit reduction algorithm.

This test code implements a reduction by explicitly coding it up in the
Phlex execution graph. The goal is to try to creating node naming issues
to ensure these either don't happen or are properly resolved by Phlex:

 - Re-uses the same Python algorithm in different nodes, this means that
   simply taking the name from reflection can not be relied upon.
 - Several Python algorithms receive the same C++ inputs, which causes
   either converter node naming problems (if converters are reused) or
   lifetime issues (if they are not).
"""


def add(i: int, j: int) -> int:
    """Add the inputs together and return the sum total.

    Use the standard `+` operator to add the two inputs together
    to arrive at their total.

    Args:
        i (int): First input.
        j (int): Second input.

    Returns:
        int: Sum of the two inputs.

    Examples:
        >>> add(1, 2)
        3
    """
    return i + j


def add_sum01(sum0: int, sum1: int) -> int:
    """Add sum0 and sum1."""
    return sum0 + sum1


def add_sum23(sum2: int, sum3: int) -> int:
    """Add sum2 and sum3."""
    return sum2 + sum3


def add_final(sum01: int, sum23: int) -> int:
    """Add sum01 and sum23."""
    return sum01 + sum23


def PHLEX_REGISTER_ALGORITHMS(m, config):
    """Register a series of `add` algorithm as transformations.

    Use the standard Phlex `transform` registration to insert nodes
    in the execution graph that receive two inputs and produces their
    sum as an ouput. The idea is a workflow from multiple independent
    sources and make sure the GIL is properly handed off such that no
    live-locks occur.

    Args:
        m (internal): Phlex registrar representation.
        config (internal): Phlex configuration representation.

    Returns:
        None
    """
    # first receive the same input x4 but return "different" output
    for i in range(4):
        m.transform(
            add,
            name="reduce%d" % i,
            input_family=config["input"],
            output_product_suffixes=["sum%d" % i],
        )

    # now reduce them pair-wise
    label = config["module_label"]
    input_family01 = [
        {"creator": f"{label}:reduce0", "layer": "event", "suffix": "sum0"},
        {"creator": f"{label}:reduce1", "layer": "event", "suffix": "sum1"},
    ]
    m.transform(
        add_sum01, name="reduce01", input_family=input_family01, output_product_suffixes=["sum01"]
    )

    input_family01 = [
        {"creator": f"{label}:reduce2", "layer": "event", "suffix": "sum2"},
        {"creator": f"{label}:reduce3", "layer": "event", "suffix": "sum3"},
    ]
    m.transform(
        add_sum23, name="reduce23", input_family=input_family01, output_product_suffixes=["sum23"]
    )

    # once more (and the configuration will add a verifier)
    input_family_final = [
        {"creator": f"{label}:reduce01", "layer": "event", "suffix": "sum01"},
        {"creator": f"{label}:reduce23", "layer": "event", "suffix": "sum23"},
    ]
    m.transform(
        add_final, name="reduce", input_family=input_family_final, output_product_suffixes=["sum"]
    )
