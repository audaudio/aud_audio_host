# Changelog

## Unreleased

### Added

- Add the initial version

### Changed

- Host audio units as nodes of the graph
- Warm plugins up, add the example and the docs
- Bound every request, follow swapped parameters

Answer a request after 8 or 30 seconds when the plugin hangs, and leave it ready
Never take a state kept before for the one that was asked for
Follow a plugin that swaps its parameter list: paramListChanges
Hand over missed controllers and programs in order, with selection and bank
Tell a parameter whose value or range is no number
Name the workgroup again after every opened device in example and README
