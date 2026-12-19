## Summary

-

## Type Of Change

- [ ] Bug fix
- [ ] Documentation
- [ ] Test-only change
- [ ] Internal refactor
- [ ] Public API change
- [ ] Binary format or validation change

## Verification

- [ ] `cmake -S . -B build`
- [ ] `cmake --build build`
- [ ] `ctest --test-dir build --output-on-failure`
- [ ] Relevant CLI or package checks

## Compatibility Checklist

- [ ] Public headers remain self-contained
- [ ] Binary IO is explicit field-by-field little-endian serialization
- [ ] No raw struct dumps were introduced
- [ ] Unknown optional blocks remain preservable where relevant
- [ ] New format behavior is documented

## Notes

Add any migration notes, known limitations, or follow-up work.
