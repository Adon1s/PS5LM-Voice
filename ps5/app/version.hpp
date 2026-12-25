// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// The app's version, semver. The one place it is set: scripts read it from
// here (scripts/release-app.sh), and git tags are voice-v<this>: PS5LM Voice
// counts its own versions, and v<n> tags are PS5LM's. Bump it with an entry in
// CHANGELOG.md.
#define PS5LM_VERSION "1.0.0"
