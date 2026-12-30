# The C++ SDK is header-only: there is nothing to build to use it (README, "Install"). This file installs it.
#
#   make install PREFIX=/usr/local   the headers, below include/emailvalidation/

CXX ?= c++
PREFIX ?= /usr/local
BUILD ?= build
CURL_VENDOR_PATCHED ?= 0
CURL_LIBS ?= -lcurl

HEADERS := $(wildcard include/emailvalidation/*.hpp)

.PHONY: all install clean
all:
	@echo "header-only: nothing to build. make install, or add include/ to your include path"

install:
	install -d $(DESTDIR)$(PREFIX)/include/emailvalidation
	install -m 644 $(HEADERS) $(DESTDIR)$(PREFIX)/include/emailvalidation/

clean:
	rm -rf $(BUILD)

# the tests are not part of a release
-include tests/tests.mk
