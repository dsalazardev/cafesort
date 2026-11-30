#!/bin/sh
# Despliegue FW-05: no habilita arranque automático ni sobrescribe FW-04.
set -eu

HOST="${1:-luckfox}"
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
BIN="$ROOT/build-arm/cafesort"
MODEL="$ROOT/assets/luckfox_rv1106/yolo26n-cafe-rv1106.rknn"
CONF="$ROOT/cafesort.conf.example"
REMOTE_BIN="/root/project/bin/cafesort-fw05"
REMOTE_MODEL="/root/project/models/yolo26n-cafe-rv1106.rknn"
REMOTE_CONF="/root/project/cafesort.conf"

if [ ! -f "$BIN" ]; then
    echo "falta $BIN; compila ARM primero" >&2
    exit 1
fi
if [ ! -f "$MODEL" ] || [ ! -f "$CONF" ]; then
    echo "faltan modelo o config" >&2
    exit 1
fi

LOCAL_SHA=$(sha256sum "$BIN" | awk '{print $1}')
ssh "$HOST" "mkdir -p /root/project/bin /root/project/models /root/project/logs /root/project/dump"
scp -q "$BIN" "$HOST:$REMOTE_BIN"
REMOTE_SHA=$(ssh "$HOST" "sha256sum '$REMOTE_BIN'" | awk '{print $1}')
if [ "$LOCAL_SHA" != "$REMOTE_SHA" ]; then
    echo "sha256 del binario no coincide: local=$LOCAL_SHA remoto=$REMOTE_SHA" >&2
    exit 1
fi
ssh "$HOST" "chmod +x '$REMOTE_BIN'"

if ! ssh "$HOST" "test -f '$REMOTE_MODEL'"; then
    scp -q "$MODEL" "$HOST:$REMOTE_MODEL"
    echo "modelo copiado"
else
    echo "modelo ya presente; no se sobrescribe"
fi

if ! ssh "$HOST" "test -f '$REMOTE_CONF'"; then
    scp -q "$CONF" "$HOST:$REMOTE_CONF"
    echo "config copiada"
else
    echo "config ya presente; no se sobrescribe"
fi

echo "desplegado: $REMOTE_BIN"
echo "sha256=$REMOTE_SHA"
echo "servicio de arranque NO habilitado por este script"
