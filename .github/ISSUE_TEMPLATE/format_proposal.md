---
name: Format proposal
about: Propose an OPX binary format, block, or compatibility change
title: "[Format]: "
labels: format-proposal
assignees: ""
---

## Summary

Describe the proposed format change.

## Motivation

Why is this needed, and what workflows does it unlock?

## Proposed Binary Layout

List fields, types, byte order, alignment, magic values, version fields, flags,
and variable-length sections. OPX on-disk data must be little-endian and
serialized field-by-field.

## Validation Rules

Describe required checks for magic, version, flags, offsets, counts, sizes,
alignment, truncation, and cross-block references.

## Compatibility

- Does this add a new block type or change an existing payload version?
- How should unknown optional/required data be handled?
- Can existing readers safely skip or preserve the data?

## Test Plan

Describe unit, CLI, rewrite, and compatibility tests.

## Documentation Plan

List documentation files that should be updated.
