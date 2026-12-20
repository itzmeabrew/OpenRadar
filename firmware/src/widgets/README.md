# Widgets

Create one directory per widget. Implement `radar::Widget` and register a long-lived instance with the scheduler.
Use the canvas bounds and cached data. Keep provider requests in the network worker.
Test new widgets against a fake canvas with fresh, stale and missing data.
