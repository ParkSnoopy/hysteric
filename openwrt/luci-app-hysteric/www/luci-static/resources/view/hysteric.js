'use strict';
'require view';
'require form';
'require fs';
'require poll';
'require ui';
'require tools.widgets as widgets';

async function service(request) {
    const result = await request;
    if (result.code !== 0) {
        throw new Error('Service action failed');
    }
    return result.stdout;
}

return view.extend({
    async render() {
        const map = new form.Map(
            'hysteric',
            _('Hysteric'),
            _('Save and apply settings before connecting. Reconnect to use changed settings.')
        );
        const section = map.section(form.NamedSection, 'main', 'gateway');
        section.tab('general', _('General'));
        section.tab('routing', _('Routing'));
        section.tab('dns', _('DNS'));

        const boot = section.taboption('general', form.Flag, 'boot', _('Connect on boot'));
        boot.rmempty = false;
        function field(key, label, datatype) {
            const o = section.taboption('general', form.Value, key, label);
            o.rmempty = false;
            if (datatype) {
                o.datatype = datatype;
            }
            return o;
        }
        field('host', _('Server'), 'host');
        field('port', _('UDP port'), 'port');
        field('username', _('Username')).validate = (id, value) =>
            /[:\r\n]/.test(value) ? _('Remove colons and line breaks.') : true;
        field('password', _('Password')).password = true;
        const tls = section.taboption('general', form.Value, 'tls', _('TLS server name'));
        tls.datatype = 'hostname';
        const cert = section.taboption(
            'general',
            form.TextValue,
            'certificate',
            _('Trusted certificate (PEM)'),
            _('Leave blank to use the system trust store. Never paste a private key.')
        );
        cert.rows = 4;
        cert.validate = (id, value) =>
            !value ||
            /^-----BEGIN CERTIFICATE-----\s[A-Za-z0-9+/=\s]+-----END CERTIFICATE-----\s*$/.test(
                value
            ) ||
            _('Enter one public PEM certificate.');

        const device = section.taboption(
            'routing',
            widgets.DeviceSelect,
            'device',
            _('LAN device'),
            _(
                'Use a trusted LAN only. External IPv6 and non-TCP/UDP traffic are blocked. Local networks bypass the proxy.'
            )
        );
        device.nocreate = true;
        device.rmempty = false;
        device.noaliases = true;
        section.taboption(
            'routing',
            form.DynamicList,
            'exclude_mac',
            _('Bypass devices (MAC)')
        ).datatype = 'macaddr';
        section.taboption(
            'routing',
            form.DynamicList,
            'exclude_net',
            _('Bypass IPv4 networks')
        ).datatype = 'cidr4';
        const dns = section.taboption(
            'dns',
            form.Value,
            'dns',
            _('DNS server'),
            _(
                'Hysteric sends IPv4 TCP and UDP queries on port 53 through the tunnel, including queries to the router.'
            )
        );
        dns.datatype = 'ip4addr("nomask")';
        dns.rmempty = false;

        const status = E('p', { role: 'status' });
        const button = E(
            'button',
            { class: 'btn cbi-button-action', type: 'button', disabled: true },
            _('Connect')
        );
        let active = false;
        let busy = false;
        let revision = 0;

        async function refresh() {
            const request = ++revision;
            try {
                const output = await service(fs.exec('/etc/init.d/hysteric', ['state']));
                const state = JSON.parse(output);
                if (request !== revision) {
                    return;
                }
                active = !!(state.active || state.pid);
                if (state.pid) {
                    status.textContent = _(
                        'Connected · %t · Upload: %1024.2mB · Download: %1024.2mB'
                    ).format(state.uptime, state.upload, state.download);
                } else if (active) {
                    status.textContent = _('Tunnel unavailable. Internet traffic is blocked.');
                } else {
                    status.textContent = _('Disconnected');
                }
                button.textContent = active ? _('Disconnect') : _('Connect');
                button.disabled = busy || map.readonly;
            } catch {
                if (request !== revision) {
                    return;
                }
                button.disabled = true;
                status.textContent = _('Service status unavailable');
            }
        }

        button.onclick = async () => {
            if (busy) {
                return;
            }
            const message = active
                ? _('Disconnect and restore direct Internet access?')
                : _(
                      'Route LAN traffic through Hysteric? If the tunnel fails, Internet traffic stays blocked until you disconnect.'
                  );
            if (!window.confirm(message)) {
                return;
            }
            busy = true;
            button.disabled = true;
            revision++;
            try {
                const request = active
                    ? fs.exec('/etc/init.d/hysteric', ['stop'])
                    : fs.exec('/etc/init.d/hysteric', ['start']);
                await service(request);
            } catch {
                const error = _(
                    'Service action failed. Check the system log and flow offloading settings.'
                );
                ui.addNotification(null, E('p', {}, error), 'error');
            } finally {
                busy = false;
                await refresh();
            }
        };

        const formNode = await map.render();
        await refresh();
        poll.add(() => (busy ? Promise.resolve() : refresh()), 3);
        return E('div', {}, [E('div', { class: 'cbi-section' }, [status, button]), formNode]);
    }
});
