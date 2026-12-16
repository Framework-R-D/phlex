"""Concurrency constants.

Equivalent of the constants in phlex::concurrency to specify the allowable
number of copies of a registered higher order function. The added `default`
is used to let the plugin make a choice based on heuristics. These values
are not mapped numerically, since they may change in tbb, so they only need
to match the C++ use in this plugin (see wrap.hpp and modulewrap.cpp).
"""

__all__ = [
    "concurrency",
]

class concurrency: # lower case to match phlex::concurrency
    """Concurrency constants matching phlex::concurrency."""
    default = -1
    unlimited = 0
    serial = 1
