# Changelog

All notable changes to the C++ SDK (`emailvalidation`). The format follows [Keep a
Changelog](https://keepachangelog.com/en/1.1.0/) and the SDK uses [Semantic Versioning](https://semver.org/): a new
vocabulary value, option or operation is a minor release; a removed or renamed public symbol is a major one.

## [1.0.2] - 2026-12-31

### Security

- Security fixes. Please update to 1.0.2.

## [1.0.1] - 2026-12-30

### Changed

- The README's first bulk example waits for the job, saves the results and stops with an error when the job did not
  complete. Only the version number changes in the code.

## [1.0.0] - 2026-12-30

The first version. Header-only C++17 for POSIX systems.

### Added

- `Client`: `validate`, `credits`, `usage` and `status`, with a timeout and a cancel token for each call.
- `Client::bulk`: `create` from a list or a file, `get`, `start`, `cancel`, `wait`, `results`, `results_stream` and
  `download`, which resumes its partial file beside the path.
- `Error` and its classes, one for each kind of failure.
- `verify_webhook` and `sign_webhook` (the Standard Webhooks scheme).
- The API's words as constants: `STATUSES`, `REASONS`, `ACTIONS` and more.
- `Transport`, the seam for your own HTTP client, and `CurlTransport`, the built-in one on the system's libcurl, which
  never follows redirects.
- `bulk().create` sends an `Idempotency-Key`, the same on every attempt of one call, so a list sent again after a lost
  answer makes one job and is charged once. It is retried after a network failure or a timeout, and after a `409` with
  `Retry-After` (the first upload is still being stored). `idempotency_key` sets your own key, for a program that may
  run twice.

