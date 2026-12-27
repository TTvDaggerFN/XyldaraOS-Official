# SPDX-License-Identifier: LicenseRef-YeeYeeAI-Proprietary
# YeeYee AI 0.2.0 local development targets

PYTHON ?= python3
CACHE_DIR ?= $(CURDIR)/.cache

.PHONY: test test-live test-all doctor models web setup-local

test:
	$(PYTHON) -m unittest -v tests.test_core tests.test_engine tests.test_providers tests.test_tools tests.test_web

test-live:
	YEEYEE_AI_CACHE_DIR="$(CACHE_DIR)" YEEYEE_AI_LIVE_TESTS=1 \
	YYAI_LIVE_EVIDENCE="$(CURDIR)/docs/test-evidence/live-local-0.2.0.json" \
	$(PYTHON) -m unittest tests.test_live_local -v

test-all: test test-live

doctor:
	./yyai doctor

models:
	./yyai models

web:
	./yyai web

setup-local:
	./scripts/setup-local-ai.sh
