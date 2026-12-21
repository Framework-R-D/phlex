"""A most basic provider.

This test code implements a simple provider to show that Python data
product can be injected into the execution graph and used by subsequent
algorithms.
"""

from typing import Dict, List

import numpy as np
import numpy.typing as npt

from phlex import Variant


class UnnamedProvider:
    """Callable provider whose annotations live on its __call__ method."""

    def __call__(self, di: "data_cell_index") -> np.int32:  # type: ignore # noqa: F821
        """Return a known value for a valid data cell index."""
        assert 0 <= di.number()
        return np.int32(17)


_specs = (
    (-42, np.int32, "ii32"),
    (42, np.uint32, "iui32"),
    (-27, np.int64, "ii64"),
    (27, np.uint64, "iui64"),
    (42.0, np.float32, "if32"),
    (-42.0, np.float64, "if64"),
)

specs = [(False, np.bool_, "ib")]
for x, t, sf in _specs:
    specs.append((x, t, sf))  # type: ignore
    specs.append((np.array([x], dtype=t), npt.NDArray[t], "v" + sf))  # type: ignore


def PHLEX_REGISTER_PROVIDERS(s, config):
    """Register python providers for all supported types.

    Use the standard Phlex `provide` registration to insert nodes in the
    execution graph that receive a data call index and produces any of the
    supported types as output.

    Args:
        s (internal): Phlex source representation.
        config (internal): Phlex configuration representation.

    Returns:
        None
    """

    def new_p(x):
        def p(di):
            assert 0 <= di.number()
            return x

        return p

    for x, t, sf in specs:
        # Repeated callable names need not be valid graph identifiers.
        f = Variant(new_p(x), {"di": "data_cell_index", "return": t}, "same name")
        s.provide(f, {"creator": "input_" + sf, "layer": "event", "suffix": sf})

    unnamed = UnnamedProvider()
    assert not hasattr(unnamed, "__name__")
    s.provide(unnamed, {"creator": "unnamed_provider", "layer": "event", "suffix": "value"})

    # add a bunch of failures to check error reporting
    try:
        s.provide(None)
        assert not "supposed to be here"
    except TypeError as e:
        assert "missing required argument" in str(e)

    try:
        s.provide(42, {"creator": "a", "layer": "b", "suffix": "c"})
        assert not "supposed to be here"
    except TypeError as e:
        assert "given provider is not callable" in str(e)

    try:
        s.provide(lambda: 42, {"creator": "a", "layer": "b", "suffix": "c"})
        assert not "supposed to be here"
    except TypeError as e:
        assert "data_cell_index" in str(e)

    try:
        f = Variant(lambda di: 42, {"di": "data_cell_index", "return": None}, "f")
        s.provide(f, {"creator": "a", "layer": "b", "suffix": "c"})
        assert not "supposed to be here"
    except TypeError as e:
        assert "provider must have an output" in str(e)

    try:
        f = Variant(lambda di: 42, {"di": "data_cell_index", "return": "object"}, "f")
        s.provide(f, {"creator": "a", "layer": "b", "suffix": "c"})
        assert not "supposed to be here"
    except TypeError as e:
        assert "unsupported output type" in str(e)

    try:
        f = Variant(lambda di: 42, {"di": "data_cell_index", "return": npt.NDArray[np.bool_]}, "f")
        s.provide(f, {"creator": "a", "layer": "b", "suffix": "c"})
        assert not "supposed to be here"
    except TypeError as e:
        assert "unsupported collection output type" in str(e)

    # annotations with ambiguous (union) type fail annotation processing
    try:
        funky = List[int] | Dict[int, int]
        f = Variant(lambda di: 42, {"di": "data_cell_index", "return": funky}, "f")
        s.provide(f, {"creator": "a", "layer": "b", "suffix": "c"})
        assert not "supposed to be here"
    except TypeError as e:
        assert "must be unambiguous" in str(e)

    # annotations with a surrogate string fail UTF-8 conversion
    try:
        surrogate = b"\x80".decode("gbk", errors="surrogateescape")
        f = Variant(lambda di: 42, {"di": "data_cell_index", "return": surrogate}, "f")
        s.provide(f, {"creator": "a", "layer": "b", "suffix": "c"})
        assert not "supposed to be here"
    except UnicodeEncodeError as e:
        assert "surrogates not allowed" in str(e)

    # provider output requires a layer and selector
    freq = Variant(lambda di: 42, {"di": "data_cell_index", "return": int}, "freq")
    for selector, msg in [
        ({"layer": "b", "suffix": "c"}, "missing creator"),
        ({"creator": "a", "suffix": "c"}, "missing layer"),
    ]:
        try:
            s.provide(freq, selector)
            assert not "supposed to be here"
        except TypeError as e:
            assert msg in str(e)

    # malformed text in a provider output is a ValueError that names the offending field
    for selector, field in [
        ({"creator": "bad creator", "layer": "b", "suffix": "c"}, "creator"),
        ({"creator": "bad:creator:name", "layer": "b", "suffix": "c"}, "creator"),
        ({"creator": "a", "layer": "1bad_layer", "suffix": "c"}, "layer"),
        ({"creator": "a", "layer": "b", "suffix": "bad suffix"}, "suffix"),
    ]:
        try:
            s.provide(freq, selector)
            assert not "supposed to be here"
        except ValueError as e:
            assert f'Invalid product selector field "{field}"' in str(e)

    try:
        s.provide(freq, {"creator": "a", "layer": "b", "suffix": "c"}, name="old_name")
        assert not "supposed to be here"
    except TypeError:
        pass


def PHLEX_REGISTER_ALGORITHMS(m, config):
    """Register python consumers as observers to check providers' output.

    Use the standard Phlex `observe` registration to insert a node in the
    execution graph that receives an input from a python provider and
    verifies what it receives.

    Args:
        m (internal): Phlex registrar representation.
        config (internal): Phlex configuration representation.

    Returns:
        None
    """

    def new_a(x):
        def a(y):
            assert y == x

        return a

    for x, t, sf in specs:
        f = Variant(new_a(x), {"y": t, "return": None}, sf + t.__name__)
        m.observe(f, input_family=[{"creator": "input_" + sf, "layer": "event"}])

    f = Variant(new_a(17), {"y": np.int32, "return": None}, "check_unnamed_provider")
    m.observe(
        f, input_family=[{"creator": "unnamed_provider", "layer": "event", "suffix": "value"}]
    )
