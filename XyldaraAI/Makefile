# SPDX-License-Identifier: LicenseRef-XyldaraAI-Proprietary
# Xyldara AI 0.2.0 local development targets

PYTHON ?= python3
CACHE_DIR ?= $(CURDIR)/.cache

.PHONY: test test-live test-all doctor models web setup-local

test:
	$(PYTHON) -m unittest -v tests.test_core tests.test_engine tests.test_providers tests.test_tools tests.test_web tests.test_os_integration

test-live:
	XYLDARA_AI_CACHE_DIR="$(CACHE_DIR)" XYLDARA_AI_LIVE_TESTS=1 \
	XYAI_LIVE_EVIDENCE="$(CURDIR)/docs/test-evidence/live-local-0.2.0.json" \
	$(PYTHON) -m unittest tests.test_live_local -v

test-all: test test-live

doctor:
	./xyai doctor

models:
	./xyai models

web:
	./xyai web

setup-local:
	./scripts/setup-local-ai.sh
