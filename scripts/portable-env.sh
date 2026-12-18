# Source from the repository root after scripts/build-portable-tls.sh on macOS.
export GIO_EXTRA_MODULES="$PWD/.build/gio-tls/tls/openssl"
export GIO_USE_TLS=openssl
export SSL_CERT_FILE="${SSL_CERT_FILE:-/etc/ssl/cert.pem}"
