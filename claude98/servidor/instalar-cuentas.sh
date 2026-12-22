#!/bin/bash
# Pone claude98-cuenta delante de Claude Code en el servicio claudewin9x
# (ver LEEME-cuentas.txt). Uso: sudo bash instalar-cuentas.sh
# Reinicia el puente: las sesiones abiertas de Claude98 se cierran.
set -euo pipefail
[[ $EUID -eq 0 ]] || { echo "Hay que ejecutarlo con sudo"; exit 1; }
cd "$(dirname "$0")"
SERVICIO=claudewin9x
DROPIN=/etc/systemd/system/$SERVICIO.service.d/cuentas.conf

# El Claude Code de verdad: el CLAUDE_CLI_PATH que tenga el servicio ahora
# (si ya era el envoltorio, el CLAUDE98_CLI de antes)
ENV=$(systemctl show "$SERVICIO" -p Environment --value)
CLI=$(tr ' ' '\n' <<<"$ENV" | sed -n 's/^CLAUDE98_CLI=//p' | tail -1)
[[ -n $CLI ]] || CLI=$(tr ' ' '\n' <<<"$ENV" | sed -n 's/^CLAUDE_CLI_PATH=//p' | tail -1)
[[ -n $CLI && $CLI != /usr/local/bin/claude98-cuenta ]] || {
    echo "No sé dónde está Claude Code: pon CLAUDE98_CLI=... a mano en $DROPIN"; exit 1; }
[[ -x $CLI ]] || echo "Aviso: $CLI no parece ejecutable (¿sin permiso para verlo?)"
echo "Claude Code: $CLI"

install -m 755 claude98-cuenta /usr/local/bin/claude98-cuenta
mkdir -p "$(dirname "$DROPIN")"
cat > "$DROPIN" <<EOF
[Service]
# Varias cuentas de Claude (LEEME-cuentas.txt)
Environment=CLAUDE_CLI_PATH=/usr/local/bin/claude98-cuenta
Environment=CLAUDE98_CLI=$CLI
EOF
systemctl daemon-reload
systemctl restart "$SERVICIO"
sleep 2
systemctl is-active "$SERVICIO"
HOME_PUENTE=$(tr ' ' '\n' <<<"$ENV" | sed -n 's/^HOME=//p' | tail -1)
if [[ -n $HOME_PUENTE ]]; then
    echo "Cuentas preparadas:"
    ls -d "$HOME_PUENTE"/cuenta-* 2>/dev/null | sed 's|.*/cuenta-|  |' || echo "  (ninguna aún)"
fi
