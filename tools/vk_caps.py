#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Summarize a GM9446 vkjson report without retaining IDs unique to a phone."""
import argparse
import json
import re
import sys
from pathlib import Path

SAMPLE = Path(__file__).resolve().parents[1] / "data/cph2205-f72.json"
GPU = (0x1010, 0x24208504)
FEATURES = """
logicOp fillModeNonSolid alphaToOne shaderClipDistance independentBlend wideLines
shaderInt16 samplerAnisotropy depthClamp robustBufferAccess multiDrawIndirect
geometryShader tessellationShader sampleRateShading dualSrcBlend
vertexPipelineStoresAndAtomics fragmentStoresAndAtomics
shaderStorageImageReadWithoutFormat shaderStorageImageWriteWithoutFormat
shaderImageGatherExtended textureCompressionASTC_LDR shaderInt64 shaderFloat64
occlusionQueryPrecise fullDrawIndexUint32
""".split()
LIMITS = """
maxComputeSharedMemorySize maxComputeWorkGroupInvocations maxComputeWorkGroupSize
maxImageDimension2D maxSamplerAnisotropy maxColorAttachments maxBoundDescriptorSets
maxPerStageDescriptorSamplers maxPerStageDescriptorStorageBuffers
framebufferColorSampleCounts framebufferDepthSampleCounts sampledImageColorSampleCounts
""".split()
# Matches the generated extension-list checks in the two pinned Mesa versions.
# In 26.3.3 the have_vulkan11 gate uses Vulkan 1.2's Vulkan11Features struct.
# No corresponding core-version exception exists for 22.1.7's maintenance1.
MODERN = {
    "VK_KHR_maintenance1": (1, 2),
    "VK_KHR_maintenance5": (1, 4),
    "VK_KHR_create_renderpass2": (1, 2),
    "VK_KHR_dynamic_rendering": (1, 3),
    "VK_KHR_descriptor_update_template": (1, 2),
}


def extensions(values):
    if not isinstance(values, list):
        raise ValueError("expected an extension list")
    names = set()
    for value in values:
        name = value["extensionName"] if isinstance(value, dict) else value
        if not isinstance(name, str) or not re.fullmatch(r"VK_[A-Za-z0-9_]{1,252}", name):
            raise ValueError("invalid Vulkan extension name")
        names.add(name)
    return sorted(names)


def project(raw):
    devices = raw.get("devices", [raw])
    matches = [d for d in devices if tuple(d.get("properties", {}).get(k)
               for k in ("vendorID", "deviceID")) == GPU]
    if len(matches) != 1:
        raise ValueError("expected exactly one Imagination GM9446 (1010:24208504)")
    d = matches[0]
    props = d["properties"]
    if props["deviceName"] != "PowerVR Rogue GM9446" or props["deviceType"] != 1:
        raise ValueError("unexpected GM9446 name or device type")
    properties = {key: int(props[key]) if key != "deviceName" else props[key]
                  for key in ("apiVersion", "deviceName", "vendorID", "deviceID",
                              "deviceType", "driverVersion")}
    if properties["apiVersion"] >> 22 != 1:
        raise ValueError("expected Vulkan 1.x")
    features = {}
    for key in FEATURES:
        if key in d["features"]:
            value = d["features"][key]
            if value not in (0, 1):
                raise ValueError("expected VkBool32")
            features[key] = bool(value)
    limits = {}
    source = props.get("limits", d.get("limits", {}))
    for key in LIMITS:
        if key not in source:
            continue
        value = source[key]
        if key == "maxComputeWorkGroupSize":
            if not isinstance(value, list) or len(value) != 3:
                raise ValueError("invalid compute work group size")
            value = [int(v) for v in value]
        elif not isinstance(value, (int, float)):
            raise ValueError("expected a numeric limit")
        limits[key] = value
    return dict(properties=properties, features=features, limits=limits,
                device_extensions=extensions(d.get("extensions", d.get("device_extensions"))),
                instance_extensions=extensions(raw.get("extensions", raw.get("instance_extensions"))))


def report(data):
    props = data["properties"]
    version = props["apiVersion"]
    api = (version >> 22, (version >> 12) & 1023)
    names = set(data["device_extensions"])
    print(f"{props['deviceName']} | Vulkan {api[0]}.{api[1]}.{version & 4095}"
          f" | driver {props['driverVersion']} | {len(names)} device extensions")
    for mesa, missing in (
        ("26.3.3", [ext for ext, core in MODERN.items() if ext not in names and api < core]),
        ("22.1.7", sorted({"VK_KHR_maintenance1"} - names)),
    ):
        status = "missing " + ", ".join(missing) if missing else "extension names pass"
        print(f"Zink {mesa} | {status}")
    print("maxBoundDescriptorSets =", data["limits"].get("maxBoundDescriptorSets", "unknown"))
    print("This checks advertised names only. No device creation, drawing or conformance claim.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("input", nargs="?", default=str(SAMPLE),
                        help="vkjson file, published sample (default), or - for stdin")
    parser.add_argument("--export", action="store_true", help="emit only the reduced JSON")
    args = parser.parse_args()
    try:
        buf = sys.stdin.buffer.read() if args.input == "-" else Path(args.input).read_bytes()
        data = project(json.loads(buf))
    except (TypeError, AttributeError, ValueError, KeyError, OSError) as exc:
        parser.error(f"invalid or unavailable GM9446 report ({type(exc).__name__})")
    if args.export:
        print(json.dumps(data, indent=2, allow_nan=False))
    else:
        report(data)


if __name__ == "__main__":
    main()
