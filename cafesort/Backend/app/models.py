from __future__ import annotations

from typing import Literal

from pydantic import BaseModel, ConfigDict, Field


class LatencyMs(BaseModel):
    model_config = ConfigDict(extra="forbid")

    decode: float = Field(ge=0)
    infer: float = Field(ge=0)
    post: float = Field(ge=0)
    total: float = Field(ge=0)


class EventIn(BaseModel):
    model_config = ConfigDict(extra="forbid")

    schema_version: Literal[1] = 1
    event_id: str = Field(min_length=1, max_length=128)
    boot_id: str = Field(min_length=1, max_length=64)
    seq: int = Field(ge=0)
    frame_id: int = Field(ge=0)
    ts_ms: int = Field(ge=0)
    ts_mono_ns: int = Field(ge=0)
    class_id: int = Field(ge=0, le=3)
    class_name: Literal["maduro", "pinton", "verde", "negro"]
    score: float = Field(ge=0, le=1)
    bbox: list[float] = Field(min_length=4, max_length=4)
    weight_g: float | None = Field(default=None, ge=0)
    latency_ms: LatencyMs
    decision_ms: float = Field(ge=0)
    result: Literal["maduro", "rechazo", "paso"]
    gate: Literal["mg90s", "sg90", "none"]
    belt_state: Literal["running", "stopped", "fault"]
    fault: str | None = None
    firmware: str = Field(min_length=1, max_length=64)
    config_hash: str = Field(min_length=1, max_length=64)
    synthetic: bool = False


class TelemetryIn(BaseModel):
    model_config = ConfigDict(extra="forbid")

    schema_version: Literal[1] = 1
    boot_id: str = Field(min_length=1, max_length=64)
    ts_ms: int = Field(ge=0)
    uptime_s: float = Field(ge=0)
    firmware: str = Field(min_length=1, max_length=64)
    rss_kb: int = Field(ge=0)
    temp_c: float | None = None
    humidity: float | None = None
    queue_depth: int = Field(ge=0)
    counters: dict[str, int] = Field(default_factory=dict)
    state: str = Field(min_length=1, max_length=32)
    last_error: str | None = None
    synthetic: bool = False
