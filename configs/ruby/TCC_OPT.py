"""Ruby entry point for the FIFO/fair TCC commit arbiter."""

from .TCC import create_system, define_options

__all__ = ["create_system", "define_options"]
