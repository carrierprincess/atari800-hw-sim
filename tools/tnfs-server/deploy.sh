#!/bin/sh
# Deploy the public TNFS server tnfs.fujibench.com on the BBS relay's instance
# (tools/bbs-relay/deploy.sh makes it). Safe to run again; a second run only replaces the content.
#
#   AWS_PROFILE=... tools/tnfs-server/deploy.sh <content folder>
#
# The content folder comes from tools/tnfs-server/make_content.sh. It travels as a tarball
# through a short-lived object in the site bucket (fetched by the box with a presigned URL, then
# deleted) and is swapped in whole on the box through SSM.
#
# On the box: tnfsd from FujiNet's spectranet repository, built from a pinned commit, serving
# /srv/tnfs read-only on UDP and TCP port 16384. It starts as root only to chroot into /srv/tnfs
# and then runs as the user tnfs, which owns nothing there. Logs go to the journal.
# In AWS: a security group of its own (UDP and TCP 16384 from anywhere) added to the instance
# beside the relay's group, and tnfs.fujibench.com pointing at the instance's Elastic IP.
set -eu
CONTENT=${1:?usage: deploy.sh <content folder>}
[ -f "$CONTENT/README.TXT" ] || { echo "no README.TXT in $CONTENT" >&2; exit 1; }
REGION=${REGION:-us-west-2}
NAME=${NAME:-fujibench-bbs-relay}          # the instance the server shares
SG_NAME=${SG_NAME:-fujibench-tnfs-server}
BUCKET=${BUCKET:-fujibench-com-site}
ZONE_NAME=${ZONE_NAME:-fujibench.com}
FQDN=${FQDN:-tnfs.fujibench.com}
PORT=16384
# tnfsd source: github.com/FujiNetWIFI/spectranet, tnfs/tnfsd.
TNFSD_COMMIT=5a82b4203d60d4f550362ec6899693b80de0ffff
TNFSD_SHA256=0b27fb62a9edcd3235209e18691955247c1c246bf61c9ed65c950cb3e462c032
TMP=$(mktemp -d)
KEY=_deploy/tnfs-content-$(date -u +%Y%m%dT%H%M%SZ).tar.gz
trap 'rm -rf "$TMP"; command aws --region "$REGION" s3 rm --quiet "s3://$BUCKET/$KEY" 2>/dev/null || true' EXIT
aws() { command aws --region "$REGION" "$@"; }

ID=$(aws ec2 describe-instances --filters "Name=tag:Name,Values=$NAME" "Name=instance-state-name,Values=running" \
    --query 'Reservations[0].Instances[0].InstanceId' --output text)
[ "$ID" != "None" ] || { echo "no running instance named $NAME" >&2; exit 1; }

# Security group: TNFS only, UDP and TCP, from anywhere.
VPC=$(aws ec2 describe-instances --instance-ids "$ID" --query 'Reservations[0].Instances[0].VpcId' --output text)
SG=$(aws ec2 describe-security-groups --filters "Name=group-name,Values=$SG_NAME" "Name=vpc-id,Values=$VPC" \
    --query 'SecurityGroups[0].GroupId' --output text)
if [ "$SG" = "None" ]; then
    SG=$(aws ec2 create-security-group --group-name "$SG_NAME" --vpc-id "$VPC" \
        --description "Public TNFS server: UDP and TCP $PORT" \
        --tag-specifications "ResourceType=security-group,Tags=[{Key=Name,Value=$SG_NAME}]" \
        --query GroupId --output text)
    aws ec2 authorize-security-group-ingress --group-id "$SG" --ip-permissions \
        "IpProtocol=udp,FromPort=$PORT,ToPort=$PORT,IpRanges=[{CidrIp=0.0.0.0/0,Description=TNFS}]" \
        "IpProtocol=tcp,FromPort=$PORT,ToPort=$PORT,IpRanges=[{CidrIp=0.0.0.0/0,Description=TNFS}]" >/dev/null
fi
SGS=$(aws ec2 describe-instances --instance-ids "$ID" \
    --query 'Reservations[0].Instances[0].SecurityGroups[].GroupId' --output text)
case " $SGS " in
    *" $SG "*) ;;
    *) aws ec2 modify-instance-attribute --instance-id "$ID" --groups $SGS "$SG" ;;
esac

# Content: tarball in the bucket, fetched by the box with a presigned URL.
tar -C "$CONTENT" --owner=0 --group=0 --mode='u=rwX,go=rX' -czf "$TMP/content.tar.gz" .
aws s3 cp --quiet "$TMP/content.tar.gz" "s3://$BUCKET/$KEY"
URL=$(aws s3 presign "s3://$BUCKET/$KEY" --expires-in 900)
SUM=$(sha256sum "$TMP/content.tar.gz" | cut -d' ' -f1)

cat > "$TMP/install.sh" <<EOF
set -e
# Fetch the content first: the presigned object is deleted when deploy.sh ends.
install -d /srv
curl -fsS -o /srv/tnfs-content.tar.gz '$URL'
echo "$SUM  /srv/tnfs-content.tar.gz" | sha256sum -c - >/dev/null
if [ ! -x /usr/local/sbin/tnfsd ] || [ "\$(cat /usr/local/share/tnfsd.commit 2>/dev/null)" != "$TNFSD_COMMIT" ]; then
    swapon -a 2>/dev/null || true
    dnf -y -q install gcc make tar gzip >/dev/null
    B=\$(mktemp -d)
    curl -fsSL -o "\$B/src.tar.gz" https://codeload.github.com/FujiNetWIFI/spectranet/tar.gz/$TNFSD_COMMIT
    echo "$TNFSD_SHA256  \$B/src.tar.gz" | sha256sum -c - >/dev/null
    tar -xzf "\$B/src.tar.gz" -C "\$B" --strip-components=1
    make -s -C "\$B/tnfs/tnfsd" OS=LINUX >/dev/null
    install -m 0755 "\$B/tnfs/tnfsd/bin/tnfsd" /usr/local/sbin/tnfsd
    echo $TNFSD_COMMIT > /usr/local/share/tnfsd.commit
    rm -rf "\$B"
fi
id tnfs >/dev/null 2>&1 || useradd --system --no-create-home --shell /sbin/nologin --user-group tnfs

# New content beside the old, then swap.
D=\$(mktemp -d /srv/tnfs-new.XXXXXX)
tar -xzf /srv/tnfs-content.tar.gz -C "\$D" --no-same-owner
rm -f /srv/tnfs-content.tar.gz
chown -R root:root "\$D"; chmod -R u=rwX,go=rX "\$D"
[ -d /srv/tnfs ] && mv /srv/tnfs /srv/tnfs-old
mv "\$D" /srv/tnfs
rm -rf /srv/tnfs-old

cat > /etc/systemd/system/tnfsd.service <<'UNIT'
[Unit]
Description=TNFS server for tnfs.fujibench.com (read-only)
After=network-online.target
Wants=network-online.target
[Service]
# Starts as root only to chroot into /srv/tnfs, then becomes tnfs (tnfsd -c).
ExecStart=/usr/local/sbin/tnfsd /srv/tnfs -c tnfs
Group=tnfs
CapabilityBoundingSet=CAP_SYS_CHROOT CAP_SETUID
NoNewPrivileges=yes
ProtectSystem=strict
ReadOnlyPaths=/srv/tnfs
ProtectHome=yes
PrivateTmp=yes
PrivateDevices=yes
ProtectKernelTunables=yes
ProtectKernelModules=yes
ProtectControlGroups=yes
RestrictAddressFamilies=AF_INET AF_UNIX
# tnfsd uses select(): keep every descriptor below FD_SETSIZE.
LimitNOFILE=1024
MemoryMax=96M
Restart=always
RestartSec=2
LogRateLimitIntervalSec=30s
LogRateLimitBurst=200
[Install]
WantedBy=multi-user.target
UNIT
# The journal holds the logs; cap it so the 8 GB disk never fills.
install -d /etc/systemd/journald.conf.d
printf '[Journal]\nSystemMaxUse=200M\nMaxRetentionSec=1month\n' > /etc/systemd/journald.conf.d/size.conf
systemctl restart systemd-journald
systemctl daemon-reload
systemctl enable tnfsd >/dev/null 2>&1
systemctl restart tnfsd
sleep 1
systemctl is-active tnfsd
EOF
python3 -c "import json,sys;print(json.dumps({'commands':[open(sys.argv[1]).read()]}))" "$TMP/install.sh" > "$TMP/params.json"
CMD=$(aws ssm send-command --instance-ids "$ID" --document-name AWS-RunShellScript \
    --comment "tnfs-server deploy" --parameters "file://$TMP/params.json" --query Command.CommandId --output text)
# Wait up to 15 minutes (the first run builds tnfsd on a t4g.nano).
for _ in $(seq 180); do
    ST=$(aws ssm get-command-invocation --command-id "$CMD" --instance-id "$ID" --query Status --output text 2>/dev/null || echo Pending)
    case "$ST" in Pending|InProgress|Delayed) sleep 5 ;; *) break ;; esac
done
aws ssm get-command-invocation --command-id "$CMD" --instance-id "$ID" \
    --query '[Status,StandardOutputContent,StandardErrorContent]' --output text

# DNS: the instance's Elastic IP.
IP=$(aws ec2 describe-addresses --filters "Name=instance-id,Values=$ID" --query 'Addresses[0].PublicIp' --output text)
[ "$IP" != "None" ] || { echo "instance $ID has no Elastic IP" >&2; exit 1; }
ZONE=$(aws route53 list-hosted-zones-by-name --dns-name "$ZONE_NAME" \
    --query "HostedZones[?Name=='$ZONE_NAME.'].Id | [0]" --output text)
aws route53 change-resource-record-sets --hosted-zone-id "$ZONE" --change-batch \
    "{\"Changes\":[{\"Action\":\"UPSERT\",\"ResourceRecordSet\":{\"Name\":\"$FQDN\",\"Type\":\"A\",\"TTL\":300,\"ResourceRecords\":[{\"Value\":\"$IP\"}]}}]}" \
    --query ChangeInfo.Status --output text
echo "tnfs: $FQDN -> $IP (instance $ID, security group $SG)"
