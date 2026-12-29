D=/etc/luma/hiphi-shell; C=5023b577ca311826f50594c95b3600a10451393a; H=32
U=https://raw.githubusercontent.com/SimplyLuma/luma/$C/src/luma-shell-presentation
mkdir -p $D && cd $D && curl -fsSO $U/presentation.js && curl -fsSO $U/presentation.css &&
echo "8f9d965c05bcf6f34a61e02b080fb81c40ad8a631ee19e981b6669ea4028828d  presentation.js" | sha256sum -c &&
sed -i "s/^const STATUS_HEIGHT = 44;/const STATUS_HEIGHT = $H;/" presentation.js &&
sed -i "/^\.luma-converged-status \.panel-button {/s/min-height: 44px/min-height: ${H}px/" presentation.css &&
mkdir -p /etc/systemd/user/org.gnome.Shell@.service.d &&
printf '[Service]\nEnvironment=G_RESOURCE_OVERLAYS=/org/gnome/shell/ui/lumaPresentation/presentation.js=%s/presentation.js:/org/gnome/shell/theme/luma-presentation.css=%s/presentation.css\n' $D $D > /etc/systemd/user/org.gnome.Shell@.service.d/hiphi-bar.conf &&
grep -c "STATUS_HEIGHT = $H;" presentation.js && grep -c "min-height: ${H}px" presentation.css && echo BAR READY
