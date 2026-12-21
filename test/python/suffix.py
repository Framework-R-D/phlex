"""A bunch of observers taking different numbers of arguments.

Simple observers to make sure that taking different numbers of
inputs are thoroughly tested.
"""


def constant_one(i: int) -> int:
    """Constant 1."""
    return 1


def constant_two(i: int) -> int:
    """Constant 2."""
    return 2


def constant_three(i: int) -> int:
    """Constant 3."""
    return 3


def constant_four(i: int) -> int:
    """Constant 4."""
    return 4


def observe_one(i: int) -> None:
    """Observe i; expect 1."""
    assert i == 1


def observe_two(i: int, j: int) -> None:
    """Observe (i, j); expect (1, 2)."""
    assert i == 1
    assert j == 2


def observe_three(i: int, j: int, k: int) -> None:
    """Observe (i, j, k); expect (1, 2, 3)."""
    assert i == 1
    assert j == 2
    assert k == 3


def observe_four(i: int, j: int, k: int, ll: int) -> None:
    """Observe (i, j, k, l); expect (1, 2, 3, 4)."""
    assert i == 1
    assert j == 2
    assert k == 3
    assert ll == 4


def PHLEX_REGISTER_ALGORITHMS(m, config):
    """Register some helpers and observers to test.

    Use the standard Phlex `observe` registration to insert nodes in
    the execution graph that receives values and verifies them.

    Args:
        m (internal): Phlex registrar representation.
        config (internal): Phlex configuration representation.

    Returns:
        None
    """
    # tests for error handling of input specifications
    for input_query in (
        {"creator": 42, "layer": "event", "suffix": "i"},
        {"creator": "input", "layer": 42, "suffix": "i"},
    ):
        try:
            m.transform(
                constant_one, input_family=[input_query], output_product_suffixes=["output_one"]
            )
            assert not "supposed to be here"
        except TypeError as e:
            # test for the one generic part in all these errors
            assert "not a string" in str(e)

    # malformed text in an input selector is a ValueError that names the offending field
    for invalid_query, field in (
        ({"creator": "bad creator", "layer": "event", "suffix": "i"}, "creator"),
        ({"creator": "input", "layer": "bad layer", "suffix": "i"}, "layer"),
        ({"creator": "input", "layer": "event", "suffix": "bad suffix"}, "suffix"),
    ):
        try:
            m.transform(
                constant_one, input_family=[invalid_query], output_product_suffixes=["output_one"]
            )
            assert not "supposed to be here"
        except ValueError as e:
            assert f'Invalid product selector field "{field}"' in str(e)

    # transforms with suffix to be used without suffix
    m.transform(
        constant_one,
        input_family=[
            {"creator": "input", "layer": "event", "suffix": "i"},
        ],
        output_product_suffixes=["output_one"],
    )
    m.transform(
        constant_two,
        input_family=[
            {"creator": "input", "layer": "event", "suffix": "i"},
        ],
        output_product_suffixes=["output_two"],
    )
    m.transform(
        constant_three,
        input_family=[
            {"creator": "input", "layer": "event", "suffix": "i"},
        ],
        output_product_suffixes=["output_three"],
    )

    # observers without suffix
    label = config["module_label"]

    # test for failing suffix (incorrect type: not a string)
    try:
        m.observe(
            observe_one,
            input_family=[
                {"creator": f"{label}:constant_one", "layer": "event", "suffix": 42},
            ],
        )
        assert not "supposed to be here"
    except TypeError as e:
        assert "not a string" in str(e)
        m.observe(
            observe_one,
            input_family=[
                {"creator": f"{label}:constant_one", "layer": "event"},
            ],
        )

    # regular
    m.observe(
        observe_two,
        input_family=[
            {"creator": f"{label}:constant_one", "layer": "event"},
            {"creator": f"{label}:constant_two", "layer": "event"},
        ],
    )
    m.observe(
        observe_three,
        input_family=[
            {"creator": f"{label}:constant_one", "layer": "event"},
            {"creator": f"{label}:constant_two", "layer": "event"},
            {"creator": f"{label}:constant_three", "layer": "event"},
        ],
    )

    # test for unsupported number of arguments (remove test once support
    # to arbitrary number of arguments becomes available
    try:
        m.observe(
            observe_three,
            input_family=[
                {"creator": f"{label}:constant_one", "layer": "event"},
                {"creator": f"{label}:constant_two", "layer": "event"},
                {"creator": f"{label}:constant_three", "layer": "event"},
                {"creator": f"{label}:constant_four", "layer": "event"},
            ],
        )
        assert not "supposed to be here"
    except TypeError:
        pass  # noqa

    # observers with suffix
    m.observe(
        observe_one,
        name="observe_one_ws",
        input_family=[
            {"creator": f"{label}:constant_one", "layer": "event", "suffix": "output_one"},
        ],
    )
    m.observe(
        observe_two,
        name="observe_two_ws",
        input_family=[
            {"creator": f"{label}:constant_one", "layer": "event", "suffix": "output_one"},
            {"creator": f"{label}:constant_two", "layer": "event", "suffix": "output_two"},
        ],
    )
    m.observe(
        observe_three,
        name="observe_three_ws",
        input_family=[
            {"creator": f"{label}:constant_one", "layer": "event", "suffix": "output_one"},
            {"creator": f"{label}:constant_two", "layer": "event", "suffix": "output_two"},
            {"creator": f"{label}:constant_three", "layer": "event", "suffix": "output_three"},
        ],
    )
