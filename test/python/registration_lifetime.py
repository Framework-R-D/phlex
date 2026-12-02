"""Exercise retained registration wrappers and methods through the embedded Python harness."""

from __future__ import annotations

from typing import Any

from phlex import Variant

_retained: dict[str, Any] = {}
_finalized: set[str] = set()
_expiration_message = "the Phlex registration callback has completed"


def _transform(value: int) -> int:
    return value


def _observe(value: int) -> None:
    assert value == 42


def _provider(index):
    assert index.number() >= 1
    _check_all_expired()
    return 42


_provider_callable = Variant(
    _provider, {"index": "data_cell_index", "return": int}, "provide_value"
)
_input = [{"creator": "input", "layer": "event", "suffix": "value"}]
_output = {"creator": "input", "layer": "event", "suffix": "value"}


def _retain(proxy, kind, retention):
    names = ("provide",) if kind == "provider" else ("transform", "observe")
    # In method mode, the bound methods are the only retained references to the wrapper.
    _retained[kind] = proxy if retention == "wrapper" else [getattr(proxy, name) for name in names]


def _check_expired(kind):
    retained = _retained[kind]
    names = ("provide",) if kind == "provider" else ("transform", "observe")
    methods = retained if isinstance(retained, list) else [getattr(retained, n) for n in names]
    for name, method in zip(names, methods, strict=True):
        if name == "provide":
            args = (_provider_callable, _output)
            kwargs = {"name": "late_provider"}
        elif name == "transform":
            args = (_transform, _input)
            kwargs = {"output_product_suffixes": ["late"], "name": "late_transform"}
        else:
            args = (_observe, _input)
            kwargs = {"name": "late_observer"}
        # Both valid and malformed calls must be rejected before registration or parsing.
        for call_args, call_kwargs in ((args, kwargs), ((), {})):
            try:
                method(*call_args, **call_kwargs)
            except RuntimeError as error:
                assert str(error) == _expiration_message
            else:
                raise AssertionError(f"expired {kind}.{name} accepted a registration")


def _check_all_expired():
    assert set(_retained) == {"provider", "module"}
    assert _finalized == {"provider", "module"}
    for kind in _retained:
        _check_expired(kind)


class _RegistrationResult:
    """Check invalidation before the callback result's final reference is released."""

    def __init__(self, kind):
        self.kind = kind

    def __del__(self):
        _check_expired(self.kind)
        _finalized.add(self.kind)


class _RegistrationFailure(RuntimeError):
    """Check the error path when C++ formats the exception after the callback exits."""

    def __init__(self, kind):
        super().__init__(kind)
        self.kind = kind

    def __str__(self):
        try:
            _check_expired(self.kind)
        except Exception as error:
            return f"proxy expiration check failed: {type(error).__name__}: {error}"
        return "Expired registration proxy verified after callback failure"


def PHLEX_REGISTER_PROVIDERS(source, config):
    """Retain a provider registrar, optionally raising instead of returning."""
    _retain(source, "provider", config["retention"])
    if config["failure"] == "provider":
        raise _RegistrationFailure("provider")
    source.provide(_provider_callable, _output)
    return _RegistrationResult("provider")


def _execute(value: int) -> int:
    _check_all_expired()
    return value


def _verify(value: int) -> None:
    _check_all_expired()
    assert value == 42


def PHLEX_REGISTER_ALGORITHMS(module, config):
    """Retain a module registrar and exercise it again during graph execution."""
    _retain(module, "module", config["retention"])
    if config["failure"] == "module":
        raise _RegistrationFailure("module")
    module.transform(_execute, _input, output_product_suffixes=["checked"], name="execute")
    module.observe(
        _verify, [{"creator": "execute", "layer": "event", "suffix": "checked"}], name="verify"
    )
    return _RegistrationResult("module")
