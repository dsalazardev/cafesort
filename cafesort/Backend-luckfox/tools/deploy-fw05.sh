#!/bin/sh
# Despliegue FW-05: copia binario/modelo/config, verifica sha256 y deja el
# arranque automatico DESACTIVADO. Un hash incorrecto aborta sin ejecutar nada.
#
# Uso: tools/deploy-fw05.sh [host]
#   CAFESORT_DEPLOY_EXPECT_SHA=<sha>  hash esperado del binario (prueba negativa
#                                     o despliegue reproducible); si no coincide
#                                     con el local, aborta antes de copiar.
set -eu

HOST="${1:-luckfox}"
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
BIN="$ROOT/build-arm/cafesort"
ASSETS="$ROOT/assets/luckfox_rv1106"
MODEL="$ASSETS/yolo26n-cafe-rv1106.rknn"
MANIFEST="$ASSETS/model_manifest.json"
CONF="$ROOT/cafesort.conf.example"
REMOTE_BIN="/root/project/bin/cafesort-fw05"
REMOTE_MODEL="/root/project/models/yolo26n-cafe-rv1106.rknn"
REMOTE_CONF="/root/project/cafesort.conf"
REMOTE_INIT="/root/project/bin/S99cafesort.disabled"

fail() {
    echo "ABORT: $*" >&2
    exit 1
}

sha_of() {
    sha256sum "$1" | awk '{print $1}'
}

remote_sha() {
    ssh "$HOST" "sha256sum '$1' 2>/dev/null" | awk '{print $1}'
}

[ -f "$BIN" ] || fail "falta $BIN; compila ARM primero"
[ -f "$MODEL" ] || fail "falta el modelo $MODEL"
[ -f "$MANIFEST" ] || fail "falta $MANIFEST"
[ -f "$CONF" ] || fail "falta $CONF"

LOCAL_SHA=$(sha_of "$BIN")
if [ -n "${CAFESORT_DEPLOY_EXPECT_SHA:-}" ] &&
   [ "$CAFESORT_DEPLOY_EXPECT_SHA" != "$LOCAL_SHA" ]; then
    fail "sha256 del binario local=$LOCAL_SHA no coincide con el esperado=$CAFESORT_DEPLOY_EXPECT_SHA; no se copia nada"
fi

MODEL_EXPECTED=$(tr -d '\n' < "$MANIFEST" |
    sed -n 's/.*"yolo26n-cafe-rv1106.rknn": *"\([0-9a-f]\{64\}\)".*/\1/p')
[ -n "$MODEL_EXPECTED" ] || fail "manifest sin sha256 del modelo"
MODEL_LOCAL=$(sha_of "$MODEL")
[ "$MODEL_LOCAL" = "$MODEL_EXPECTED" ] ||
    fail "modelo local=$MODEL_LOCAL no coincide con manifest=$MODEL_EXPECTED"

ssh "$HOST" "mkdir -p /root/project/bin /root/project/models /root/project/logs /root/project/dump"

# Binario: se copia a un temporal y solo se mueve si el hash coincide.
scp -q "$BIN" "$HOST:$REMOTE_BIN.new"
REMOTE_SHA=$(remote_sha "$REMOTE_BIN.new")
if [ "$LOCAL_SHA" != "$REMOTE_SHA" ]; then
    ssh "$HOST" "rm -f '$REMOTE_BIN.new'"
    fail "sha256 del binario no coincide: local=$LOCAL_SHA remoto=$REMOTE_SHA"
fi
ssh "$HOST" "chmod +x '$REMOTE_BIN.new' && mv '$REMOTE_BIN.new' '$REMOTE_BIN'"

# Modelo: nunca se sobrescribe en silencio; si el remoto difiere, aborta.
MODEL_REMOTE=$(remote_sha "$REMOTE_MODEL")
if [ -z "$MODEL_REMOTE" ]; then
    scp -q "$MODEL" "$HOST:$REMOTE_MODEL"
    MODEL_REMOTE=$(remote_sha "$REMOTE_MODEL")
    echo "modelo copiado"
fi
[ "$MODEL_REMOTE" = "$MODEL_EXPECTED" ] ||
    fail "modelo remoto=$MODEL_REMOTE no coincide con manifest=$MODEL_EXPECTED"

if ! ssh "$HOST" "test -f '$REMOTE_CONF'"; then
    scp -q "$CONF" "$HOST:$REMOTE_CONF"
    echo "config copiada"
else
    echo "config ya presente; no se sobrescribe"
fi

# Script de arranque instalado DESACTIVADO: vive fuera de /etc/init.d.
ssh "$HOST" "cat > '$REMOTE_INIT'" <<'EOF'
#!/bin/sh
# CafeSort run. DESACTIVADO por defecto. Para habilitarlo (decision del dueño):
#   cp /root/project/bin/S99cafesort.disabled /etc/init.d/S99cafesort
#   chmod +x /etc/init.d/S99cafesort
case "$1" in
  start)
    CAFESORT_RKNN_LIB=/root/project/lib/librknnmrt.so \
      /root/project/bin/cafesort-fw05 run \
      --model /root/project/models/yolo26n-cafe-rv1106.rknn \
      --config /root/project/cafesort.conf \
      >> /root/project/logs/run.log 2>&1 &
    ;;
  stop)
    killall cafesort-fw05 2>/dev/null
    ;;
esac
EOF
ssh "$HOST" "chmod 644 '$REMOTE_INIT'; test ! -e /etc/init.d/S99cafesort" ||
    fail "/etc/init.d/S99cafesort existe: el arranque automatico esta habilitado"

echo "desplegado: $REMOTE_BIN"
echo "sha256 binario=$REMOTE_SHA"
echo "sha256 modelo=$MODEL_REMOTE (manifest OK)"
echo "arranque: $REMOTE_INIT instalado DESACTIVADO (no esta en /etc/init.d)"
