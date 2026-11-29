# Preserve administrator configuration during upgrades.
config() {
  NEW="$1"
  OLD="${NEW%.new}"
  if [ ! -e "$OLD" ] && [ ! -L "$OLD" ]; then
    mv "$NEW" "$OLD"
  elif [ -f "$OLD" ] && cmp -s "$OLD" "$NEW"; then
    rm -f "$NEW"
  fi
}
config etc/default/localed.new
