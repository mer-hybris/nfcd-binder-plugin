# -*- Mode: makefile-gmake -*-

.PHONY: clean all

all:
%:
	@$(MAKE) -C test_nfc_adapter $*
	@$(MAKE) -C test_nfc_api $*
	@$(MAKE) -C test_nfc_watcher $*

clean: unitclean
	rm -f coverage/*.gcov
	rm -fr coverage/report
