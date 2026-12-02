"""Verify that a retained Phlex module wrapper cannot be used after registration."""

from __future__ import annotations

from typing import Any

_retained_module: Any = None


def _unused_transform(i: int) -> int:
    """Return input unchanged."""
    return i


def _unused_observer(i: int) -> None:
    """Ignore input."""


def check_retained_module(i: int) -> None:
    """Attempt to register algorithms on the retained module wrapper after registration."""
    del i
    selector = [{"creator": "input", "layer": "event", "suffix": "i"}]
    try:
        _retained_module.transform(
            _unused_transform,
            input_family=selector,
            output_product_suffixes=["late_out"],
        )
    except RuntimeError as exc:
        if "cannot be used outside PHLEX_REGISTER_ALGORITHMS" not in str(exc):
            raise AssertionError(f"Unexpected RuntimeError from transform: {exc}") from exc
    else:
        raise AssertionError("Expected RuntimeError from retained module.transform")

    _retained_module.observe(_unused_observer, input_family=selector)


def PHLEX_REGISTER_ALGORITHMS(m: Any, config: Any) -> None:
    """Retain the module wrapper and register an observer that uses it at runtime.

    Args:
        m: Phlex module registration wrapper.
        config: Phlex module configuration wrapper.
    """
    del config
    global _retained_module
    _retained_module = m
    m.observe(
        check_retained_module,
        input_family=[{"creator": "input", "layer": "event", "suffix": "i"}],
    )
